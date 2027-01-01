#include "Planet/GHTerrainToolComponent.h"
#include "Planet/GHPlanetCatalog.h"
#include "Planet/GHPlanetCharacter.h"
#include "Interaction/GHSiteRay.h"
#include "Planet/GHHomeScene.h"
#include "Planet/GHFallenRock.h"
#include "Building/GHBuildingDebris.h"
#include "Building/GHPartShape.h"
#include "Debug/GHDebug.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"

using GH::Interaction::ESiteResult;

UGHTerrainToolComponent::FDecision UGHTerrainToolComponent::Authority;
#if WITH_DEV_AUTOMATION_TESTS
UGHTerrainToolComponent::FTestBrush UGHTerrainToolComponent::TestBrush;
#endif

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
    if (!Pawn.CanSendInput() || History.Last == MAX_int32) return 0;
    ServerEditTerrain(FGHActionEpoch(Pawn), Request, ++History.Last);
    return History.Last;
}

TOptional<FGHTerrainReply> UGHTerrainToolComponent::BeginEdit(const FGHTerrainRequest& Request, int32 Operation)
{
    if (History.Begin(Operation)) return {};
    const auto* Previous = History.Receipts.Find(Operation);
    if (!Previous)
        return FGHTerrainReply{false, INVTEXT("施工请求已过期或序号无效"), Operation, true};
    // 已销毁的两个移动目标都可能解析成空指针，仍要核对原来的对象标识。
    if (!Previous->Request.MovingTarget.HasSameIndexAndSerialNumber(Request.MovingTarget) ||
        !FGHTerrainRequest::StaticStruct()->CompareScriptStruct(&Previous->Request, &Request, 0))
        return FGHTerrainReply{false, INVTEXT("同一操作号的施工内容不一致"), Operation, true};
    auto Reply = Previous->Reply;
    Reply.bReplay = true;
    return Reply;
}

void UGHTerrainToolComponent::ServerEditTerrain_Implementation(const FGHActionEpoch& Epoch, const FGHTerrainRequest& Request, int32 Operation)
{
    auto& Walker = Character();
    if (Walker.GetNetMode() != NM_DedicatedServer || !Epoch.Matches(Walker)) return;
    if (const auto Previous = BeginEdit(Request, Operation))
        return ClientBrushResult(Epoch, *Previous);
    auto Reply = Authority.IsBound() ? Authority.Execute(*this, Epoch, Request) :
        FGHTerrainReply{false, INVTEXT("地形服务未就绪")};
    // 施工、结算或重生可能切换控制期，旧操作不能污染新会话的回执。
    if (!Epoch.Matches(Walker)) return;
    Reply.Operation = Operation;
    History.Record(Request, Reply);
    ClientBrushResult(Epoch, Reply);
}

void UGHTerrainToolComponent::ClientBrushResult_Implementation(const FGHActionEpoch& Epoch, const FGHTerrainReply& Reply)
{
    if (!Epoch.Matches(Character()) || Reply.Operation <= LastReply.Operation || Reply.Operation > History.Last) return;
    LastReply = Reply;
    // 长按时可有多笔在途，按到达顺序反馈首次结果，重放不再次提示。
    if (Reply.bReplay) return;
    Character().ShowToolFeedback(Reply.bSuccess, Reply.Message,
        GH::Debug::Read(GetWorld(), EGHParam::TerrainFeedback) / 1000.);
}
