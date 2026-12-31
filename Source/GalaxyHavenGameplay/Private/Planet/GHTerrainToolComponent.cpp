#include "Planet/GHTerrainToolComponent.h"
#include "Home/GHHome.h"
#include "Planet/GHPlanetCatalog.h"
#include "Planet/GHPlanetCharacter.h"
#include "Interaction/GHSiteRay.h"
#include "Planet/GHHomeScene.h"
#include "Planet/GHFallenRock.h"
#include "Building/GHBuildingDebris.h"
#include "Building/GHBuildingSync.h"
#include "Building/GHBuildGeometry.h"
#include "Building/GHPartShape.h"
#include "Debug/GHDebug.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Galaxy/GHPlayerIdentity.h"
#include "GameFramework/Controller.h"
#include "Inventory/GHInventoryComponent.h"

using GH::Interaction::ESiteResult;

static ESiteResult TraceTerrain(const AGHPlanetCharacter& Pawn, FVector Eye, FVector Aim,
    FHitResult& Hit, const GH::Planet::FDrillStroke* Stroke)
{
    using namespace GH::Planet;
    const GH::Interaction::FSiteArea Area{Pawn.GetActorLocation(), GH::Debug::Read(Pawn.GetWorld(), EGHParam::TerrainReach)};
    const double DistanceSq = FVector::DistSquared(Eye, Area.Center);
    const double Length = DistanceSq > FMath::Square(900.) ? FTerrainBrush::ProbeCm + 2. : 3000.;
    GH::Interaction::FSiteRay Ray(Pawn, Eye, Aim, Hit, false);
    if (DistanceSq > FMath::Square(Area.RadiusCm + Length) || !Ray.Cast(Length)) return ESiteResult::Miss;
    if (Stroke) Stroke->Project(Eye, Ray.Aim, Length, Hit);
    if (const auto Result = Ray.Check(Area); Result != ESiteResult::Ready) return Result;
    // 肩部视线忽略目标本身。树干与地表共用场景，只排除命中组件。
    if (Cast<AGHFallenRock>(Hit.GetActor()) || Cast<AGHBuildingDebris>(Hit.GetActor()))
        Ray.Query.AddIgnoredActor(Hit.GetActor());
    else if (Hit.GetComponent() && Ray.Scene->TreeId(Hit.GetComponent()) != INDEX_NONE)
        Ray.Query.AddIgnoredComponent(Hit.GetComponent());
    return Ray.CheckBody();
}

double GH::Planet::FTerrainBrush::CuttingRadiusCm() const
{
    // 最小档只在建筑上改为一格半径，可在单根方材内留出孔壁。
    return HalfMeters == MinSteps ? Building::Geometry::DrillStepCm : FMath::Clamp(RadiusCm() * .4,20.,100.);
}

FTransform GH::Planet::FDrillStroke::Frame() const
{
    const auto* Actor = Moving.Get();
    return Actor ? Actor->GetActorTransform() : FTransform::Identity;
}

bool GH::Planet::FDrillStroke::Project(FVector Eye, FVector Aim, double Length, FHitResult& Hit) const
{
    if (!Id || !TargetId || Moving.IsStale() || Hit.bStartPenetrating) return false;
    const auto Pose = Frame();
    const auto Axis = Pose.TransformVectorNoScale(Inward);
    const auto Last = Pose.TransformPosition(End);
    const double Cos = Aim.Dot(Axis);
    if (Cos <= UE_KINDA_SMALL_NUMBER) return false;
    const double T = (Last-Eye).Dot(Axis)/Cos;
    if (T < 0. || T > Length || (Hit.bBlockingHit && Hit.Distance <= T+.1)) return false;
    const auto Point = Eye+Aim*T;
    const double Shift = FVector::DistSquared(Last,Point);
    // 只借用上次已切开的圆盘。正对紧邻的实层时保留真实落点，按住可继续钻深。
    if (Shift > Radius*Radius || (Hit.bBlockingHit && Shift < FMath::Square(Building::Geometry::DrillStepCm*.5) &&
        FMath::IsNearlyEqual((Hit.ImpactPoint-Last).Dot(Axis),Depth,.1))) return false;
    Hit = FHitResult(Moving.Get(),nullptr,Point,-Axis);
    Hit.bBlockingHit = true;
    Hit.Distance = float(T);
    return true;
}

bool GH::Planet::FDrillStroke::Advance(uint32 StrokeId, const FHitResult& Hit, double RadiusCm)
{
    if (!Hit.bBlockingHit || Hit.bStartPenetrating || Hit.ImpactPoint.ContainsNaN() ||
        !FMath::IsFinite(RadiusCm) || RadiusCm <= 0.) return false;
    auto* Group = Cast<AGHBuildingDebris>(Hit.GetActor());
    const auto Pose = Group ? Group->GetActorTransform() : FTransform::Identity;
    const FVector Point = Pose.InverseTransformPosition(Hit.ImpactPoint);
    FVector Axis = Pose.InverseTransformVectorNoScale(-Hit.ImpactNormal);
    if (!Axis.Normalize()) return false;
    FVector From = Point, To = Point;
    if (StrokeId && Id == StrokeId)
    {
        // 一笔可以跨越多个构件，但不能跳到另一刚体或穿过空隙误切后墙。
        if (Moving.IsStale() || Moving.Get() != Group) return false;
        const double Along = (Point-End).Dot(Inward);
        constexpr double Skin = Building::Geometry::DrillStepCm * .5;
        if (Along < -Skin || Along > Depth+.1) return false;
        // 持续钻进相邻实层时另起截面。扫过孔壁时仍沿本笔的原平面移动。
        if (Along < Depth-.1 || Axis.Dot(Inward) < 1.-UE_KINDA_SMALL_NUMBER)
        {
            Axis = Inward;
            To = Point-Axis*Along;
            const double Span = 2.*FMath::Max(Radius,Depth);
            From = Radius == RadiusCm && FVector::DistSquared(End,To) <= Span*Span ? End : To;
        }
    }
    Id = StrokeId;
    Moving = Group;
    Start = From;
    End = To;
    Inward = Axis;
    Radius = RadiusCm;
    Depth = Building::Module::PitchCm;
    return true;
}

FGHTerrainRequest::FGHTerrainRequest(const AGHGalaxyGameState& State, const GH::Planet::FTerrainBrush& Brush,
    FVector Origin, FVector Direction, FVector Hit)
    : Eye(Origin), Aim(Direction), ImpactPoint(Hit), Tool(uint8(Brush.Tool)), RadiusSteps(Brush.HalfMeters),
      TerrainRevision(State.Planet().Revision()), BuildRevision(State.Planet().Structures().Revision()),
      CoverageGeneration(State.Planet().LocalCoverage()), TuningRevision(Brush.Revision)
{
}

UGHTerrainToolComponent::UGHTerrainToolComponent()
{
    SetIsReplicatedByDefault(true);
}

AGHPlanetCharacter& UGHTerrainToolComponent::Character() const
{
    return *CastChecked<AGHPlanetCharacter>(GetOwner());
}

ESiteResult UGHTerrainToolComponent::TraceBrush(GH::Planet::FTerrainBrush Brush,
    FVector Eye, FVector Aim, FHitResult& Hit, const GH::Planet::FDrillStroke* Stroke) const
{
    using namespace GH::Planet;
    Brush.Tune(GetWorld());
    if (!Brush.IsValid()) return ESiteResult::Miss;
    const auto Result = TraceTerrain(Character(),Eye,Aim,Hit,Stroke);
    if (Result != ESiteResult::Ready) return Result;
    if (Protected(*GetWorld(), Character().GetActorLocation())) return ESiteResult::Protected;
    if (Hit.GetComponent() && Hit.GetComponent()->ComponentHasTag(TEXT("HomeSurface")))
    {
        // 贴壁挖掘会变成隧道，保护范围覆盖从实际命中面到洞底的整段笔刷。
        auto Actual = Brush;
        Actual.FitSurface(Hit, Aim);
        const FVector End = Actual.Tool == ETool::Tunnel ?
            Hit.ImpactPoint + Aim.GetSafeNormal() * (Actual.LengthM * 100.) : Hit.ImpactPoint;
        if (CrossesProtected(*GetWorld(), Hit.ImpactPoint, End, Actual.RadiusCm())) return ESiteResult::Protected;
        if (Role(*GetWorld()) == EGHPlanetRole::Resource)
        {
            const auto& Planet = GetWorld()->GetGameState<AGHGalaxyGameState>()->Planet();
            const auto& Sites = Planet.Terrain()->Landmarks();
            const FVector A = Planet.Frame().ToLocal(Hit.ImpactPoint), B = Planet.Frame().ToLocal(End);
            const FVector Nearest = A == B ? A : FMath::ClosestPointOnSegment(Sites.Training, A, B);
            if (Sites.InTrainingGround(Nearest, Actual.RadiusM())) return ESiteResult::Protected;
        }
    }
    else if (Protected(*GetWorld(), Hit.ImpactPoint, Cast<AGHFallenRock>(Hit.GetActor()) ? Brush.RadiusCm() : 0.))
        return ESiteResult::Protected;
    if (!Hit.GetComponent()) return Stroke && Brush.Tool == ETool::Dig ? ESiteResult::Ready : ESiteResult::Miss;
    if (Brush.Tool == ETool::Dig)
    {
        if (const auto* Scene = Cast<AGHHomeScene>(Hit.GetActor()); Scene && Scene->TreeId(Hit.GetComponent()) != INDEX_NONE)
            return ESiteResult::Ready;
        if (Cast<AGHFallenRock>(Hit.GetActor())) return ESiteResult::Ready;
        if (const auto* Group = Cast<AGHBuildingDebris>(Hit.GetActor()))
            return Group->IsActiveGroup() ? ESiteResult::Ready : ESiteResult::Miss;
        if (const auto* Box = Cast<UGHBuildingBox>(Hit.GetComponent()))
        {
            const auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
            const auto& Parts = State->Planet().Structures().Pieces();
            if (!Parts.IsValidIndex(Box->PieceIndex)) return ESiteResult::Miss;
            const auto& Part = Parts[Box->PieceIndex];
            if (!Part.Active() || !Part.Owns(Box)) return ESiteResult::Miss;
            // 完整刀具由本次按压和命中面确定。CheckOpening 对所有实际切中的构件统一预检。
            return ESiteResult::Ready;
        }
    }
    if (!Hit.GetComponent()->ComponentHasTag(TEXT("HomeSurface"))) return ESiteResult::Miss;
    auto* Scene = Cast<AGHHomeScene>(Hit.GetActor());
    const double Radius = Brush.RadiusCm() + (Brush.Tool == ETool::Fill ?
        GH::Debug::Read(GetWorld(), EGHParam::TerrainClearance) : 0.);
    if (!Scene || !Scene->EnsureMovement(Hit.ImpactPoint, Hit.ImpactPoint, Radius)) return ESiteResult::Pending;

    // 填土时为胶囊和插值误差留出空间，防止角色被埋进新网格。
    if (Brush.Tool == ETool::Fill)
    {
        const FVector Target = Hit.ImpactPoint;
        // 检查现场所有玩家，包括发起者和正在经过施工区域的其他玩家。
        if (GetWorld()->OverlapAnyTestByObjectType(Target, FQuat::Identity, FCollisionObjectQueryParams(ECC_Pawn),
            FCollisionShape::MakeSphere(Radius))) return ESiteResult::Overlap;
        // 填土不能覆盖已落地的岩块、树干或建筑。
        FCollisionObjectQueryParams Objects(ECC_PhysicsBody);
        Objects.AddObjectTypesToQuery(ECC_WorldDynamic);
        if (GetWorld()->OverlapAnyTestByObjectType(Target, FQuat::Identity, Objects,
            FCollisionShape::MakeSphere(Brush.RadiusCm()))) return ESiteResult::Overlap;
    }
    return ESiteResult::Ready;
}

int32 UGHTerrainToolComponent::SubmitTerrain(const FGHTerrainRequest& Request)
{
    const auto& Pawn = Character();
    if (!Pawn.CanSendInput() || LastOperation == MAX_int32) return 0;
    ServerEditTerrain(FGHActionEpoch(Pawn), Request, ++LastOperation);
    return LastOperation;
}

void UGHTerrainToolComponent::ServerEditTerrain_Implementation(const FGHActionEpoch& Epoch, const FGHTerrainRequest& Request, int32 Operation)
{
    auto& Walker = Character();
    if (Walker.GetNetMode() != NM_DedicatedServer || !Epoch.Matches(Walker)) return;

    // 同一角色上的可靠 RPC 按序到达。即使本次被拒绝，也不能在冷却结束或现场改变后重放。
    if (LastOperation == MAX_int32 || Operation != LastOperation + 1) return;
    LastOperation = Operation;
    if (!GH::Home::Allowed(Walker, Request.TargetPiece > 0 ? EGHHomeRight::Dismantle : EGHHomeRight::Build))
        return ClientBrushResult(Epoch, false, INVTEXT("需要家园协作权限。"));

    const auto Active = GH::Planet::TerrainTool(Walker.HeldItem());
    if (!Walker.Actions().Allows(EGHMotion::Tool))
    {
        ClientBrushResult(Epoch, false, INVTEXT("请先停止当前动作或下车"));
        return;
    }
    if (!Active || uint8(*Active) != Request.Tool)
    {
        ClientBrushResult(Epoch, false, NSLOCTEXT("GHPlanet", "WrongTool", "请先装备对应的地形工具"));
        return;
    }
    GH::Planet::FTerrainBrush Brush(*Active, Request.RadiusSteps);
    Brush.Tune(GetWorld());
    if (Request.TuningRevision < 0 || Brush.Revision != Request.TuningRevision)
    {
        ClientBrushResult(Epoch, false, INVTEXT("施工参数已变更，请重新瞄准"));
        return;
    }
    if (!Brush.IsValid())
    {
        ClientBrushResult(Epoch, false, NSLOCTEXT("GHPlanet","InvalidRadius","工具半径超出范围"));
        return;
    }
    auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
    auto* Scene = State ? State->Planet().Scene() : nullptr;
    if (!Scene || !Scene->IsReady() || !State->Planet().Structures().IsReady() ||
        Request.Eye.ContainsNaN() || !Request.Aim.IsNormalized() || Request.ImpactPoint.ContainsNaN()) return;
    const double Now = GetWorld()->GetTimeSeconds();
    if (Now < NextEditTime) return;
    auto* Controller = Walker.GetController();
    const auto Applied = [&](FVector Point)
    {
        // 地基变更可能触发换控，提交后的存档仍归原操作者。
        if (State->Planet().Role() == EGHPlanetRole::Home && IsValid(Controller) &&
            !GH::Players::CommitCharacter(Controller)) return false;
        if (!Epoch.Matches(Walker)) return false;
        NextEditTime = Now + GH::Debug::Read(GetWorld(), EGHParam::TerrainInterval) / 1000.;
        Walker.Hands().StartUse(Point);
        return true;
    };
    // 由角色和当前工具限定作用区。区外修改不影响射线，区内仍须重新瞄准。
    auto& Structures = State->Planet().Structures();
    Structures.AdvanceBurns();
    if (!Epoch.Matches(Walker)) return;
    const double Extra = Brush.Tool == GH::Planet::ETool::Tunnel ? Brush.LengthM * 100. :
        GH::Debug::Read(GetWorld(), EGHParam::TerrainClearance);
    const double Margin = Request.TargetPiece > 0 ?
        Brush.CuttingRadiusCm() + GH::Building::Module::PitchCm + GH::Building::Geometry::DrillStepCm :
        Brush.RadiusCm() + Extra;
    const FBox Area = FBox::BuildAABB(Walker.GetActorLocation(), FVector(Brush.RangeCm + Margin)) +
        Request.Eye;
    const auto* Sync = Controller->FindComponentByClass<UGHBuildingSync>();
    if (!Sync || !Sync->CanEdit(Request.TerrainRevision, Request.BuildRevision, Request.CoverageGeneration) ||
        !Sync->Covers(Area) || !State->Planet().IsCurrentSite(Request.TerrainRevision, Request.BuildRevision, Area) ||
        Structures.Revision() == MAX_int32)
    {
        ClientBrushResult(Epoch, false, INVTEXT("施工现场已改变，请重新瞄准"));
        return;
    }
    if (Request.TreeId != INDEX_NONE || Request.TargetPiece || Request.MovingTarget.IsValid())
    {
        FHitResult Hit;
        FText Feedback;
        // 先复核真实射线与命中偏差。由 DrillObject 核对对象和设施保护，保留具体拒绝原因。
        auto* MovingTarget = Request.MovingTarget.Get();
        const auto* Stroke = Request.DrillStroke && Request.DrillStroke == LastCut.Id &&
            Request.TargetPiece == LastCut.TargetId && !Request.MovingTarget.IsStale() &&
            Request.MovingTarget == LastCut.Moving && Request.TreeId == INDEX_NONE ? &LastCut : nullptr;
        const auto Result = TraceBrush(Brush, Request.Eye, Request.Aim, Hit, Stroke);
        if (Result == ESiteResult::Protected) Feedback = INVTEXT("保护区禁止采集或破坏");
        if (Result == ESiteResult::Pending)
            Feedback = GH::Building::PlacementMessage(GH::Building::EPlacement::Pending);
        const bool bApplied = Walker.HeldItem() == EGHHeldItem::Drill && Result == ESiteResult::Ready &&
            (Hit.GetComponent() || Stroke) &&
            FVector::DistSquared(Request.ImpactPoint,Hit.ImpactPoint) <= FMath::Square(MovingTarget ? 60. : 2.) &&
            Epoch.Matches(Walker) && DrillObject(Epoch, Hit, Request, Brush, Feedback);
        if (bApplied && !Applied(Hit.ImpactPoint)) return;
        if (!bApplied && Feedback.IsEmpty()) Feedback = INVTEXT("目标已变化，请重新瞄准");
        ClientBrushResult(Epoch, bApplied, Feedback);
        return;
    }
    const auto* Inventory = UGHInventoryComponent::ForPlayer(Walker);
    if (!Inventory || ((Brush.bPaidFill || Brush.Tool != GH::Planet::ETool::Fill) && !Inventory->GetSnapshot().bFreeTerrain &&
        (Request.InventoryRevision <= 0 || Inventory->GetSnapshot().Revision != Request.InventoryRevision)))
    {
        ClientBrushResult(Epoch, false, NSLOCTEXT("GHPlanet", "StaleBag", "库存已变化，请重新瞄准施工"));
        return;
    }
    FText Message;
    if (!Epoch.Matches(Walker)) return;
    const bool bSuccess = !EditTerrain(Brush, Request.Eye, Request.Aim, &Request.ImpactPoint, &Message).IsEmpty();
    if (!bSuccess && Message.IsEmpty())
        Message = NSLOCTEXT("GHPlanet", "Rejected", "施工未生效，请检查目标与周围玩家后重试");
    if (bSuccess && !Applied(Request.ImpactPoint)) return;
    ClientBrushResult(Epoch, bSuccess, Message);
}

void UGHTerrainToolComponent::ClientBrushResult_Implementation(const FGHActionEpoch& Epoch, bool bSuccess, const FText& Message)
{
    if (!Epoch.Matches(Character())) return;
    Character().ShowToolFeedback(bSuccess, Message,
        GH::Debug::Read(GetWorld(), EGHParam::TerrainFeedback) / 1000.);
}

TArray<FIntVector> UGHTerrainToolComponent::EditTerrain(GH::Planet::FTerrainBrush Brush, FVector Eye, FVector Aim,
    const FVector* ExpectedHit, FText* Feedback)
{
    const auto& Walker = Character();
    if (!Walker.HasAuthority() || !Walker.Actions().Allows(EGHMotion::Tool)) return {};
    const FGHActionEpoch Epoch(Walker);
    Brush.Tune(GetWorld());
    FHitResult Hit;
    const auto Result = TraceBrush(Brush, Eye, Aim, Hit);
    if (Result != ESiteResult::Ready || !Hit.GetComponent()->ComponentHasTag(TEXT("HomeSurface")))
    {
        if (Feedback && Result == ESiteResult::Protected) *Feedback = INVTEXT("保护区禁止地形编辑");
        if (Feedback && Result == ESiteResult::Pending)
            *Feedback = GH::Building::PlacementMessage(GH::Building::EPlacement::Pending);
        UE_LOG(LogTemp, Verbose, TEXT("GalaxyHaven terrain rejected tool=%d result=%d"), int32(Brush.Tool), int32(Result));
        return {};
    }
    if (ExpectedHit || Walker.HeldItem() == EGHHeldItem::Drill) Brush.FitSurface(Hit,Aim);
    const auto Tool = Brush.Tool;
    // 服务端仍独立求交。只容许射线网络量化带来的小误差，避免斜坡上滑到别的面。
    if (ExpectedHit && (ExpectedHit->ContainsNaN() || FVector::DistSquared(*ExpectedHit, Hit.ImpactPoint) > FMath::Square(2.)))
    {
        UE_LOG(LogTemp, Verbose, TEXT("GalaxyHaven terrain rejected stale target"));
        return {};
    }
    auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
    if (!State || !State->Planet().Terrain()) return {};
    auto* Bag = UGHInventoryComponent::ForPlayer(Walker);
    if (!Bag) return {};
    using namespace GH::Inventory;
    const int32 InventoryRevision = Bag->GetSnapshot().Revision;
    // 正式家园回填先用泥土，再用石材。原料不足整笔拒绝，挖回时按实际回填材料结算。
    const bool bFill = Tool == GH::Planet::ETool::Fill;
    const bool bFreeFill = bFill && !Brush.bPaidFill;
    const auto Plan = State->Planet().Terrain()->PlanBrush(Brush, State->Planet().Frame().ToLocal(Hit.ImpactPoint),
        Aim, bFill && Brush.bPaidFill ? Bag->GetSnapshot().Quantity(Soil) : MAX_int32);
    // 游戏线程内同步结算。库存拒绝时不改密度、承重、碰撞或同步队列。
    FText Error;
    auto Dirty = State->Planet().CommitBrush(Plan, [&]
    {
        if (!Epoch.Matches(Walker) || !IsValid(Bag)) return false;
        return bFreeFill || Bag->ApplyMaterials(Plan.Amounts, InventoryRevision, Error, bFill ? EGrant::Materials : EGrant::Gather);
    }, &Error);
    if (Dirty.IsEmpty())
    {
        if (Feedback && !Error.IsEmpty()) *Feedback = Error;
        return {};
    }
    if (Feedback && bFreeFill) *Feedback = NSLOCTEXT("GHPlanet","FreeFill","已填充 · 不消耗材料");
    else if (Feedback)
    {
        FString Summary;
        for (int32 I = 0; I < ResourceCount; ++I)
            if (Plan.Amounts[I]) Summary += FString::Printf(TEXT("%s %+d   "), GH::Inventory::MaterialName(I), Plan.Amounts[I]);
        *Feedback = FText::FromString(Summary.TrimEnd());
    }
    UE_LOG(LogTemp, Display, TEXT("GalaxyHaven terrain committed player=%s tool=%d samples=%d chunks=%d total=%d radius=%.1fm"),
        *Walker.GetName(), int32(Tool), Plan.Samples.Num(), Dirty.Num(), State->Planet().Terrain()->GetChanges().Num(), Brush.RadiusM());
    return Dirty;
}

bool UGHTerrainToolComponent::DrillObject(const FGHActionEpoch& Epoch, const FHitResult& Hit, const FGHTerrainRequest& Request,
    const GH::Planet::FTerrainBrush& Brush, FText& Feedback)
{
    using namespace GH::Building;
    auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
    auto* Scene = State ? State->Planet().Scene() : nullptr;
    const auto Current = [&] { return Epoch.Matches(Character()); };
    const int32 TargetPiece = Request.TargetPiece;
    auto* MovingTarget = Request.MovingTarget.Get();
    if (!GetOwner()->HasAuthority() || !Scene || !Scene->IsReady() || (MovingTarget && Hit.GetActor() != MovingTarget))
        return false;
    if (Request.TreeId != INDEX_NONE)
    {
        // 一次只能伐掉射线实际命中的那棵树。木材入包失败时保留树木与地形修订。
        if (TargetPiece || MovingTarget || Scene->TreeId(Hit.GetComponent()) != Request.TreeId) return false;
        auto* Bag = UGHInventoryComponent::ForPlayer(Character());
        if (!Bag) return false;
        GH::Inventory::FAmounts Reward{};
        Reward[GH::Inventory::Wood] = State->Planet().Terrain()->TreeWood();
        if (!State->Planet().ChopTree(Request.TreeId, [&]
            { return Current() && Bag->ApplyMaterials(Reward, Request.InventoryRevision, Feedback, GH::Inventory::EGrant::Gather); })) return false;
        Feedback = FText::Format(INVTEXT("木材 +{0}"), FText::AsNumber(Reward[GH::Inventory::Wood]));
        return true;
    }
    const FVector Point = Hit.ImpactPoint;
    if (TargetPiece == INDEX_NONE)
    {
        auto* Rock = Cast<AGHFallenRock>(MovingTarget);
        return Rock && State->Planet().ChipRock(*Rock, Point, Brush.RadiusCm(), Current);
    }
    auto& Structures = State->Planet().Structures();
    if (TargetPiece <= 0 || !GH::Planet::CanBuild(*GetWorld())) return false;
    auto Cut = LastCut;
    if (!Cut.Advance(Request.DrillStroke,Hit,Brush.CuttingRadiusCm())) return false;
    // 笔画只连接服务端已确认且仍在当前施工范围内的落点。
    if (FVector::DistSquared(Character().GetActorLocation(),Cut.Frame().TransformPosition(Cut.Start)) >
        FMath::Square(Brush.RangeCm)) Cut.Start = Cut.End;
    EPlacement Status;
    if (MovingTarget)
    {
        auto* Group = Cast<AGHBuildingDebris>(MovingTarget);
        if (!Group) return false;
        Status = Structures.CutDebris(*Group, TargetPiece, Cut, Current);
    }
    else
    {
        const auto* Box = Cast<UGHBuildingBox>(Hit.GetComponent());
        if (Hit.GetComponent() && !Box) return false;
        Status = Structures.Drill(Box, TargetPiece, Cut, Current);
    }
    if (Status != EPlacement::Ready)
        Feedback = Status == EPlacement::MillInUse ? INVTEXT("请先完成支撑上的生产工单") : PlacementMessage(Status);
    else if (Current())
    {
        Cut.TargetId = TargetPiece;
        LastCut = Cut;
    }
    return Status == EPlacement::Ready;
}
