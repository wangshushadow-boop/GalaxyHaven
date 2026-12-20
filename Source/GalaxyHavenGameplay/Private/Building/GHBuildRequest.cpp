#include "Building/GHBuildRequest.h"
#include "Debug/GHDebug.h"
#include "Building/GHBlueprintComponent.h"
#include "Inventory/GHInventoryComponent.h"
#include "Building/GHBuildGeometry.h"
#include "Engine/OverlapResult.h"
#include "Building/GHBuildingDebris.h"
#include "Planet/GHPlanetCharacter.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Planet/GHHomeScene.h"

AGHPlanetCharacter::FBuildDecision AGHPlanetCharacter::BuildAuthority;

void FGHBuildTuning::Normalize()
{
    const FGHBuildTuning Defaults;
    const auto Bound = [](double& Value, double Fallback, double Low, double High)
    {
        Value = FMath::Clamp(FMath::IsFinite(Value) ? Value : Fallback, Low, High);
    };
    // 允许调试时关掉对齐或内嵌。脱离距离不可小于进入距离。
    LiftStepCm = FMath::Clamp(LiftStepCm, 1, 100);
    MaxLiftSteps = FMath::Clamp(MaxLiftSteps, 0, 24);
    Bound(FreeDepthCm, Defaults.FreeDepthCm, 40., 800.);
    Bound(SnapDepthCm, Defaults.SnapDepthCm, FreeDepthCm, 800.);
    Bound(MinGroundDot, Defaults.MinGroundDot, .5, 1.);
    Bound(ContactSkinCm, Defaults.ContactSkinCm, 0., 1.);
    Bound(DecorInsetCm, Defaults.DecorInsetCm, 0., 5.);
    Bound(SnapEnterCm, Defaults.SnapEnterCm, 0., 50.);
    Bound(SnapExitCm, Defaults.SnapExitCm, SnapEnterCm, 75.);
}

int32 GH::Building::PlacementVersion(const UWorld& World)
{
    const auto* Store = World.GetSubsystem<UGHDebugTuning>();
    return Store ? Store->Revision(EGHParam::SnapEnter) : 0;
}

double GH::Building::CapacityScale(const UWorld& World)
{
    return GH::Debug::Read(&World, EGHParam::CapacityScale);
}

GH::Building::FLoadRules GH::Building::LoadRules(const UWorld& World)
{
    return {CapacityScale(World), GH::Debug::Read(&World, EGHParam::DeckMargin)};
}

int32 GH::Building::TurnDegrees(const UWorld& World, EPart Kind)
{
    // 只影响下一次转动。旧朝向和蓝图仍使用原有 15° 编码。
    EGHParam Id;
    switch (Kind)
    {
    case EPart::Foundation: Id = EGHParam::FoundationTurn; break;
    case EPart::Fence: Id = EGHParam::FenceTurn; break;
    case EPart::Decor: Id = EGHParam::DecorTurn; break;
    case EPart::Wall: Id = EGHParam::WallTurn; break;
    case EPart::Post: Id = EGHParam::PostTurn; break;
    case EPart::Beam: return 180;
    default: Id = EGHParam::PlateTurn; break;
    }
    return int32(GH::Debug::Read(&World, Id));
}

FGHBuildTuning GH::Building::Tuning(const UWorld& World)
{
    const auto* State = World.GetGameState<AGHGalaxyGameState>();
    auto Settings = State ? State->GetChart().Placement : FGHBuildTuning{};
    if (const auto* Store = World.GetSubsystem<UGHDebugTuning>())
    {
        Settings.LiftStepCm = int32(Store->Get(EGHParam::LiftStep));
        Settings.MaxLiftSteps = int32(Store->Get(EGHParam::MaxLift));
        Settings.FreeDepthCm = Store->Get(EGHParam::FreeDepth);
        Settings.SnapDepthCm = Store->Get(EGHParam::SnapDepth);
        Settings.MinGroundDot = Store->Get(EGHParam::MinDot);
        Settings.ContactSkinCm = Store->Get(EGHParam::Skin);
        Settings.DecorInsetCm = Store->Get(EGHParam::Inset);
        Settings.SnapEnterCm = Store->Get(EGHParam::SnapEnter);
        Settings.SnapExitCm = Store->Get(EGHParam::SnapExit);
    }
    return Settings;
}

FText GH::Building::PlacementMessage(EPlacement Result)
{
    switch (Result)
    {
    case EPlacement::Ready: return NSLOCTEXT("GHBuilding", "Built", "已建造");
    case EPlacement::NoChange: return NSLOCTEXT("GHBuilding", "NoChange", "原址构件完整，无需重建");
    case EPlacement::MillInUse: return NSLOCTEXT("GHBuilding", "MillInUse", "锯木厂工单尚未领取，暂时无法拆除地基");
    case EPlacement::Conflict: return NSLOCTEXT("GHBuilding", "Conflict", "现场已改变，请检查冲突构件");
    case EPlacement::Limit: return NSLOCTEXT("GHBuilding", "Limit", "蓝图或原址记录超过上限");
    case EPlacement::Miss: return NSLOCTEXT("GHBuilding", "Miss", "请瞄准地表或已有构件");
    case EPlacement::TooFar: return NSLOCTEXT("GHBuilding", "Range", "距离过远，请靠近");
    case EPlacement::Blocked: return NSLOCTEXT("GHBuilding", "Blocked", "视线被挡住了");
    case EPlacement::NeedFloor: return NSLOCTEXT("GHBuilding", "Floor", "请先放置地基");
    case EPlacement::NeedSupport: return NSLOCTEXT("GHBuilding", "Support", "缺少可承重的支点");
    case EPlacement::Uneven: return NSLOCTEXT("GHBuilding", "Uneven", "地面高差过大或支撑不足");
    case EPlacement::Occupied: return NSLOCTEXT("GHBuilding", "Occupied", "位置已被玩家或物体占用");
    case EPlacement::Overload: return NSLOCTEXT("GHBuilding", "Overload", "结构会失稳，请增加支撑");
    case EPlacement::Shortage: return NSLOCTEXT("GHBuilding", "Shortage", "背包中的建材不足");
    case EPlacement::Undamaged: return NSLOCTEXT("GHBuilding", "Undamaged", "积木完好，无需修复");
    case EPlacement::Cooldown: return NSLOCTEXT("GHBuilding", "Cooldown", "请稍后再试射");
    case EPlacement::NeedWholeWall: return NSLOCTEXT("GHBuilding", "NeedWholeWall", "请瞄准完整木墙，先补齐缺口或移除延伸部分");
    case EPlacement::NeedPost: return NSLOCTEXT("GHBuilding", "NeedPost", "请瞄准仍固定在地基上的立柱");
    case EPlacement::BrokenJoint: return NSLOCTEXT("GHBuilding", "BrokenJoint", "该接头已断开，请切换接头");
    case EPlacement::Stale: return NSLOCTEXT("GHBuilding", "Stale", "现场已变化，请重新瞄准");
    default: return NSLOCTEXT("GHBuilding", "Invalid", "无效的建造请求");
    }
}

GH::Building::EPlacement AGHPlanetCharacter::PreviewBuild(FVector Eye, FVector Aim, GH::Building::EPart Part,
    int32 Turns, GH::Building::FPiece& Plan, FGHBuildRequest& Request, bool bFreeGround, int32 LiftSteps,
    int32 Rotation, int32 PreferredSlot, int32 GuideId, FText* Hint) const
{
    using namespace GH::Building;
    using GH::Planet::EBrushResult;
    Request = {};
    Plan = {};
    if (Hint) *Hint = FText::GetEmpty();
    if (Part > EPart::Decor || Part == EPart::Block || Turns < 0 || Turns >= 24 ||
        Rotation < 0 || Rotation >= 24 || PreferredSlot < INDEX_NONE || PreferredSlot > 7 || GuideId < 0 ||
        LiftSteps < 0 || LiftSteps > Tuning(*GetWorld()).MaxLiftSteps) return EPlacement::Invalid;
    FHitResult Hit;
    const auto Ray = TraceSite(Eye, Aim, Hit);
    if (Ray == EBrushResult::TooFar) return EPlacement::TooFar;
    if (Ray == EBrushResult::Blocked) return EPlacement::Blocked;
    if (Ray != EBrushResult::Ready) return EPlacement::Miss;
    const auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
    if (!State || !State->HomeTerrain || !State->IsBuildingReady() || State->TerrainRevision < 0) return EPlacement::Stale;

    Request.Eye = Eye;
    Request.Aim = Aim;
    Request.Hit = Hit.ImpactPoint;
    Request.Kind = static_cast<uint8>(Part);
    Request.Turns = static_cast<uint8>(Turns);
    Request.Revision = State->GetBuildRevision();
    Request.TerrainRevision = State->GetTerrainRevision();
    Request.PlacementRevision = GH::Building::PlacementVersion(*GetWorld());
    Request.bFreeGround = bFreeGround;
    Request.LiftSteps = uint8(LiftSteps);
    const auto Result = GH::Building::Plan(*GetWorld(), GH::Planet::HomeCenter, State->HomePieces,
        Hit, Part, Turns, bFreeGround, LiftSteps, Plan, Request.TargetId, Rotation, PreferredSlot, GuideId, Hint);
    Request.Rotation = uint8(Rotation);
    Request.PreferredSlot = PreferredSlot;
    Request.GuideId = GuideId;
    Request.ExpectedRotation = Plan.Rotation;
    Request.Level = Plan.Level;
    Request.HostId = Plan.HostId;
    Request.Offset = Plan.Offset;
    Request.Slot = Plan.Slot;
    if (Result != EPlacement::Ready) return Result;
    if (FVector::DistSquared(Plan.Pose().GetLocation(), GetActorLocation()) > FMath::Square(GH::Debug::Read(GetWorld(),EGHParam::Reach)))
        return EPlacement::TooFar;
    Request.ExpectedFloor = Plan.Floor.GetLocation();
    return EPlacement::Ready;
}

GH::Building::EPlacement AGHPlanetCharacter::PreviewDismantle(FVector Eye, FVector Aim,
    GH::Building::FPiece& Plan, FGHBuildRequest& Request) const
{
    using namespace GH::Building;
    using GH::Planet::EBrushResult;
    Request = {};
    Plan = {};
    FHitResult Hit;
    const auto Ray = TraceSite(Eye, Aim, Hit);
    if (Ray == EBrushResult::TooFar) return EPlacement::TooFar;
    if (Ray == EBrushResult::Blocked) return EPlacement::Blocked;
    if (Ray != EBrushResult::Ready) return EPlacement::Miss;
    const auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
    if (!State || !State->HomeTerrain || !State->IsBuildingReady() || State->TerrainRevision < 0) return EPlacement::Stale;
    if (const auto* Box = Cast<UGHBuildingBox>(Hit.GetComponent()))
    {
        if (!State->HomePieces.IsValidIndex(Box->PieceIndex)) return EPlacement::Miss;
        const auto& Target = State->HomePieces[Box->PieceIndex];
        if (!Target.Fixed() || !Target.Owns(Box)) return EPlacement::Stale;
        // 静态积木用逐格擦除工具，不能把整个连通片当作单件拆掉。
        if (Target.Kind == EPart::Block) return EPlacement::Invalid;
        Plan = Target;
        Request.Action = EGHBuildAction::Dismantle;
    }
    else if (const auto* Group = Cast<AGHBuildingDebris>(Hit.GetActor()); Group && Group->IsActiveGroup())
    {
        Plan = Group->GetMembers()[0].Piece();
        Plan.GroupId = Group->GetGroupId();
        Request.GroupId = Plan.GroupId;
        Request.Action = EGHBuildAction::Clear;
    }
    else return EPlacement::Miss;
    Request.Eye = Eye;
    Request.Aim = Aim;
    Request.Hit = Hit.ImpactPoint;
    Request.TargetId = Plan.Id;
    Request.Kind = uint8(Plan.Kind);
    Request.Slot = Plan.Slot;
    Request.Revision = State->GetBuildRevision();
    Request.TerrainRevision = State->GetTerrainRevision();
    Request.PlacementRevision = GH::Building::PlacementVersion(*GetWorld());
    return EPlacement::Ready;
}

GH::Building::EPlacement AGHPlanetCharacter::PreviewJoint(FVector Eye, FVector Aim, uint8 JointIndex,
    GH::Building::FPiece& Plan, FGHBuildRequest& Request) const
{
    using namespace GH::Building;
    // 射线选择柱件，玩家在同一柱脚的两个接头中选一侧。已断接头仍可查看。
    const auto Result = PreviewDismantle(Eye, Aim, Plan, Request);
    if (Result != EPlacement::Ready) return Result;
    if (Request.Action != EGHBuildAction::Dismantle || Plan.Kind != EPart::Post)
    {
        Request = {};
        Plan = {};
        return EPlacement::NeedPost;
    }
    Request.Action = EGHBuildAction::StrikeJoint;
    Request.LowerId = Plan.HostId ? Plan.HostId : Plan.FloorId;
    Request.JointIndex = JointIndex;
    if (JointIndex >= 2) return EPlacement::Invalid;
    if (Plan.BrokenSupports.Contains(Request.LowerId) || Plan.JointDamage(JointIndex) >= JointHealth)
        return EPlacement::BrokenJoint;
    return EPlacement::Ready;
}

GH::Building::EPlacement AGHPlanetCharacter::PreviewBlast(FVector Eye, FVector Aim,
    GH::Building::FPiece& Plan, FGHBuildRequest& Request, TArray<int32>* Targets) const
{
    using namespace GH::Building;
    if (Targets) Targets->Reset();
    // 与拆除共用真实表面、角色视线和距离判定。已脱落的残件不能作为引爆目标。
    const auto Result = PreviewDismantle(Eye, Aim, Plan, Request);
    if (Result != EPlacement::Ready) return Result;
    if (Request.Action != EGHBuildAction::Dismantle)
    {
        Request = {};
        Plan = {};
        return EPlacement::Miss;
    }
    Request.Action = EGHBuildAction::Blast;
    const auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
    const double Radius = State->GetBlastRadius();
    if (Radius <= 0 || !FMath::IsFinite(Radius)) return EPlacement::Stale;
    for (const auto& Part : State->GetHomePieces())
    {
        if (!Geometry::BlastHits(Part, Request.Hit, Radius)) continue;
        if (!Targets) return EPlacement::Ready;
        Targets->Add(Part.Id);
    }
    return Targets && !Targets->IsEmpty() ? EPlacement::Ready : EPlacement::NoChange;
}

GH::Building::EPlacement AGHPlanetCharacter::PreviewWall(FVector Eye, FVector Aim, FVector EndAim, EGHBuildAction Action,
    GH::Building::FPiece& Plan, FGHBuildRequest& Request, GH::Building::FWallEdit* Edit,
    GH::Building::Wall::EOpening Opening) const
{
    using namespace GH::Building;
    Request = {};
    Plan = {};
    if (Opening > Wall::EOpening::Arch || (Opening != Wall::EOpening::Free &&
        (Action != EGHBuildAction::Cut || !Aim.Equals(EndAim, UE_SMALL_NUMBER)))) return EPlacement::Invalid;
    Request.Opening = uint8(Opening);
    Wall::EStroke Stroke;
    switch (Action)
    {
    case EGHBuildAction::Cut: Stroke = Wall::EStroke::Cut; break;
    case EGHBuildAction::Patch: Stroke = Wall::EStroke::Patch; break;
    case EGHBuildAction::Line: Stroke = Wall::EStroke::Line; break;
    case EGHBuildAction::Fill: Stroke = Wall::EStroke::Fill; break;
    case EGHBuildAction::Erase: Stroke = Wall::EStroke::Erase; break;
    default: return EPlacement::Invalid;
    }
    const auto* World = GetWorld();
    const auto* State = World ? World->GetGameState<AGHGalaxyGameState>() : nullptr;
    const auto* Scene = State ? State->GetHomeScene() : nullptr;
    if (!Scene || !Scene->IsReady() || !State->IsBuildingReady() || !State->HomeTerrain ||
        State->GetTerrainRevision() < 0) return EPlacement::Stale;
    const FVector Body = GetActorLocation();
    if ((!HasAuthority() && !IsLocallyControlled()) || !IsPlayerControlled() || Eye.ContainsNaN() ||
        Aim.ContainsNaN() || EndAim.ContainsNaN() || !Aim.Normalize() || !EndAim.Normalize()) return EPlacement::Invalid;
    if (FVector::DistSquared(Eye, Body) > FMath::Square(ViewRadiusCm)) return EPlacement::TooFar;

    // 已开洞处没有碰撞，按墙的设计平面投影。起点锁定最近的墙，终点不能越到另一面。
    const auto Project = [Eye](const FPiece& Part, FVector Ray, FVector& Local, double& Distance)
    {
        const FTransform Pose = Part.Pose();
        const FVector Origin = Pose.InverseTransformPosition(Eye);
        const FVector Direction = Pose.InverseTransformVector(Ray);
        if (FMath::Abs(Direction.X) < UE_KINDA_SMALL_NUMBER) return false;
        Distance = -Origin.X / Direction.X;
        if (Distance <= 0 || Distance > 3000.) return false;
        Local = Origin + Direction * Distance;
        Local.X = 0;
        return Wall::InBounds(Local);
    };
    FCollisionQueryParams Query(SCENE_QUERY_STAT(HomeWall), true, this);
    FHitResult Hit;
    World->LineTraceSingleByChannel(Hit, Eye, Eye + Aim * 3000, ECC_Visibility, Query);
    const auto* HitBox = Cast<UGHBuildingBox>(Hit.GetComponent());
    const auto* Direct = HitBox && State->HomePieces.IsValidIndex(HitBox->PieceIndex) ?
        &State->HomePieces[HitBox->PieceIndex] : nullptr;
    if (Direct && (!Direct->Fixed() || !Direct->Owns(HitBox))) return EPlacement::Stale;
    const FPiece* Target = nullptr;
    FVector From = FVector::ZeroVector, To = FVector::ZeroVector;
    double Best = DBL_MAX;
    for (const auto& Part : State->HomePieces)
    {
        if (Part.Kind != EPart::Wall || !Part.Fixed() || !Part.Body.IsValid()) continue;
        FVector Local;
        double Distance;
        if (!Project(Part, Aim, Local, Distance)) continue;
        // 空的延伸区域不能遮住另一面实墙。
        if (&Part != Direct && Distance >= Best) continue;
        Best = Distance;
        Target = &Part;
        From = Local;
        if (&Part == Direct) break;
    }
    // 从地基顶面向内 40 厘米范围可起第一笔。中心面不一定与起笔射线相交，先吸附到底行。
    FPiece NewWall;
    const auto Foot = [](const FPiece& WallPiece, FVector Point)
    {
        constexpr double Limit = Wall::BaseRadius * Wall::CellWidth;
        const double Y = WallPiece.Pose().InverseTransformPosition(Point).Y;
        return FVector(0, FMath::Clamp(Y, -Limit, Limit), Wall::CellCenter(0).Z);
    };
    if ((Action == EGHBuildAction::Line || Action == EGHBuildAction::Fill) &&
        Direct && (Direct->Kind == EPart::Foundation || IsDeck(Direct->Kind)) &&
        Hit.ImpactNormal.Dot(Direct->Floor.GetUnitAxis(EAxis::Z)) > .99)
    {
        const FVector P = Direct->Floor.InverseTransformPosition(Hit.ImpactPoint);
        if (FMath::Max(FMath::Abs(P.X), FMath::Abs(P.Y)) >= 160.)
        {
            NewWall.Kind = EPart::Wall;
            NewWall.FloorId = Direct->FloorId;
            NewWall.HostId = IsDeck(Direct->Kind) ? Direct->Id : 0;
            NewWall.Level = NewWall.HostId ? 1 : 0;
            NewWall.Floor = Direct->Floor;
            NewWall.Slot = NearestEdge(P);
            Target = State->HomePieces.FindByPredicate([&](const FPiece& Part)
            {
                return Part.Fixed() && Part.Kind == EPart::Wall &&
                    Part.FloorId == NewWall.FloorId && Part.HostId == NewWall.HostId && Part.Slot == NewWall.Slot;
            });
            if (!Target) Target = &NewWall;
            From = Foot(*Target, Hit.ImpactPoint);
        }
    }
    if (!Target) return EPlacement::Miss;
    if (Aim.Equals(EndAim, UE_SMALL_NUMBER)) To = From;
    else
    {
        double EndDistance;
        if (!Project(*Target, EndAim, To, EndDistance))
        {
            // 俯视横拖时，射线可能平行于墙或穿过地基后才与墙相交。只允许在原边带内继续。
            if (!NewWall.FloorId || !World->LineTraceSingleByChannel(Hit, Eye, Eye + EndAim * 3000,
                ECC_Visibility, Query) || Hit.GetComponent() != HitBox ||
                Hit.ImpactNormal.Dot(Direct->Floor.GetUnitAxis(EAxis::Z)) <= .99) return EPlacement::Miss;
            const FVector P = Direct->Floor.InverseTransformPosition(Hit.ImpactPoint);
            if (FMath::Max(FMath::Abs(P.X), FMath::Abs(P.Y)) < 160. || NearestEdge(P) != Target->Slot)
                return EPlacement::Miss;
            To = Foot(*Target, Hit.ImpactPoint);
        }
    }
    const auto Pose = Target->Pose();
    const FVector Start = Pose.TransformPosition(From);
    const FVector End = Pose.TransformPosition(To);
    if (FVector::DistSquared(Start, Body) > FMath::Square(GH::Debug::Read(World,EGHParam::Reach)) ||
        FVector::DistSquared(End, Body) > FMath::Square(GH::Debug::Read(World,EGHParam::Reach))) return EPlacement::TooFar;
    Request.Action = Action;
    Request.Eye = Eye;
    Request.Aim = Aim;
    Request.EndAim = EndAim;
    Request.Hit = Start;
    Request.TargetId = Target == &NewWall ? Direct->Id : Target->OriginalId();
    Request.Kind = uint8(EPart::Wall);
    Request.Slot = Target->Slot;
    Request.Revision = State->GetBuildRevision();
    Request.TerrainRevision = State->GetTerrainRevision();
    Request.PlacementRevision = GH::Building::PlacementVersion(*GetWorld());
    // 补墙预览按本地基静态件试算静载，保留原墙历史片段以追踪已断接头。
    TArray<FPiece> FloorParts;
    if (Wall::Adds(Stroke) && !Edit)
        for (const auto& Part : State->HomePieces)
            if (Part.FloorId == Target->FloorId && (Part.Fixed() || Part.WallId == Request.TargetId))
                FloorParts.Add(Part);
    const auto& Input = FloorParts.IsEmpty() ? State->HomePieces : FloorParts;
    FWallEdit Pending;
    const auto Result = PlanWall(Input, Request.TargetId, From, To, Stroke, Plan, Edit ? &Pending : nullptr,
        Target == &NewWall ? NewWall.Slot : INDEX_NONE, Opening, LoadRules(*GetWorld()));
    if (Result != EPlacement::Ready) return Result;

    for (const auto& Part : State->HomePieces)
    {
        if (!Part.Fixed() || Part.Kind != EPart::Wall || Part.OriginalId() != Request.TargetId) continue;
        auto* Box = Part.Body.Get();
        if (!Box) return EPlacement::Stale;
        Query.AddIgnoredComponent(Box);
        for (USceneComponent* Child : Box->GetAttachChildren())
            if (auto* Extra = Cast<UGHBuildingBox>(Child)) Query.AddIgnoredComponent(Extra);
    }
    if (Wall::Adds(Stroke))
    {
        // 仅测试新材料，含操作人自己。任何一个盒有冲突就拒绝整笔。
        FCollisionObjectQueryParams Objects(ECC_Pawn);
        Objects.AddObjectTypesToQuery(ECC_PhysicsBody);
        Objects.AddObjectTypesToQuery(ECC_WorldDynamic);
        Objects.AddObjectTypesToQuery(ECC_WorldStatic);
        const auto& Settings = Tuning(*World);
        TArray<FOverlapResult> Overlaps;
        for (const auto& Shape : Wall::Boxes(Plan.Cells))
        {
            Overlaps.Reset();
            World->OverlapMultiByObjectType(Overlaps, Pose.TransformPosition(Shape.Center), Pose.GetRotation(),
                Objects, FCollisionShape::MakeBox(Shape.Extent - FVector(Settings.ContactSkinCm)));
            for (const auto& Other : Overlaps)
            {
                const auto* Box = Cast<UGHBuildingBox>(Other.GetComponent());
                if (!Box || !State->HomePieces.IsValidIndex(Box->PieceIndex)) return EPlacement::Occupied;
                const auto& Existing = State->HomePieces[Box->PieceIndex];
                if (!Existing.Fixed() || !Existing.Owns(Box)) return EPlacement::Occupied;
                // 可忽略同一原墙的静态分片。角色仍需逐个检查，不复用已忽略操作人的视线查询。
                if (Existing.Kind == EPart::Wall && Existing.OriginalId() == Request.TargetId) continue;
                if (!Geometry::AllowsSeam(Plan, Existing, Settings.DecorInsetCm)) return EPlacement::Occupied;
            }
        }
    }
    const FVector Sight = Body + GetActorUpVector() * 50;
    const auto Blocked = [&](const FVector& Point)
    {
        return World->LineTraceTestByChannel(Eye, Point, ECC_Visibility, Query) ||
            World->LineTraceTestByChannel(Sight, Point, ECC_Visibility, Query);
    };
    // 切补的扫掠边缘、框选内部同样受 12 米和双视线约束，只复核实际变化的格心。
    for (int32 I = 0; I < Plan.Cells.Num(); ++I)
    {
        if (!Plan.Cells[I]) continue;
        const FVector Point = Pose.TransformPosition(Wall::CellCenter(I));
        if (FVector::DistSquared(Point, Body) > FMath::Square(GH::Debug::Read(World,EGHParam::Reach))) return EPlacement::TooFar;
        if (Blocked(Point)) return EPlacement::Blocked;
    }
    // 保留切补的中心线检查，跨越空洞时也不能穿过障碍物。
    if (Action == EGHBuildAction::Cut || Action == EGHBuildAction::Patch)
    {
        const int32 Steps = FMath::Max(1, FMath::CeilToInt(FVector::Distance(Start, End) / Wall::CellHeight));
        for (int32 I = 0; I <= Steps; ++I)
            if (Blocked(FMath::Lerp(Start, End, double(I) / Steps))) return EPlacement::Blocked;
    }
    if (Edit) *Edit = MoveTemp(Pending);
    return EPlacement::Ready;
}

GH::Building::EPlacement AGHPlanetCharacter::Build(FVector Eye, FVector Aim, GH::Building::EPart Part, int32 Turns,
    GH::Building::FPiece& Plan, bool bCommit)
{
    using namespace GH::Building;
    FGHBuildRequest Request;
    const auto Result = PreviewBuild(Eye, Aim, Part, Turns, Plan, Request);
    if (!bCommit || Result != EPlacement::Ready) return Result;
    if (!HasAuthority()) return SubmitBuild(Request) ? EPlacement::Ready : EPlacement::Invalid;
    int32 Id = 0;
    return BuildAuthority.IsBound() ? BuildAuthority.Execute(*this, Request, Id) : EPlacement::Invalid;
}

int32 AGHPlanetCharacter::SubmitBuild(const FGHBuildRequest& Request)
{
    if (!IsLocallyControlled() || HasAuthority() || NextBuildOperation == MAX_int32) return 0;
    if (Request.Action == EGHBuildAction::Block && GH::Building::Block::IsShot(GH::Building::Block::ETool(Request.BlockTool)) &&
        HeldItem() == EGHHeldItem::BlockGun) Equipment->StartUse(Request.Hit);
    ServerBuild(Request, ++NextBuildOperation);
    return NextBuildOperation;
}

void AGHPlanetCharacter::ServerBuild_Implementation(const FGHBuildRequest& Request, int32 Operation)
{
    // 可靠 RPC 在同一角色通道按序到达。先查回执再复核版本，窗口外的旧号也不能再次执行。
    FGHBuildReply Reply;
    Reply.Operation = Operation;
    const auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
    if (const auto* Previous = BuildReceipts.Find(Operation))
    {
        Reply = Previous->Reply;
        Reply.bReplay = true;
        // 不能拿旧回执确认另一个槽位、朝向或接头。保留首笔结果供原请求重放。
        if (!FGHBuildRequest::StaticStruct()->CompareScriptStruct(&Previous->Request, &Request, 0))
        {
            Reply.Result = GH::Building::EPlacement::Invalid;
            Reply.PieceId = 0;
            Reply.SiteId.Invalidate();
            Reply.Action = Request.Action;
        }
    }
    else if (Operation > 0 && LastProcessedBuild < MAX_int32 && Operation == LastProcessedBuild + 1)
    {
        LastProcessedBuild = Operation;
        Reply.Action = Request.Action;
        // 旧拆除请求仅供内部选取和管理工具使用，玩家不能绕开钻机整件删除。
        if (Request.Action == EGHBuildAction::Dismantle || Request.Action == EGHBuildAction::Clear)
            Reply.Result = GH::Building::EPlacement::Invalid;
        else if (BuildAuthority.IsBound()) Reply.Result = BuildAuthority.Execute(*this, Request, Reply.PieceId);
        Reply.Revision = State ? State->GetBuildRevision() : 0;
        if (Reply.Result == GH::Building::EPlacement::Ready && Reply.Action == EGHBuildAction::Block &&
            GH::Building::Block::IsShot(GH::Building::Block::ETool(Request.BlockTool))) Equipment->StartUse(Request.Hit);
        const bool bBatch = Reply.Action == EGHBuildAction::Blueprint || Reply.Action == EGHBuildAction::Rebuild;
        if (bBatch && GetController())
        {
            if (const auto* Bag = GetController()->FindComponentByClass<UGHInventoryComponent>())
                Reply.InventoryRevision = Bag->GetSnapshot().Revision;
            if (Reply.Result == GH::Building::EPlacement::Ready)
                Reply.SiteId = GetController()->FindComponentByClass<UGHBlueprintComponent>()->LastSite;
        }
        // 仅在首次成功提交实体构件或新积木后播放，重放和拒绝不产生动作。
        if (Reply.Result == GH::Building::EPlacement::Ready &&
            (bBatch || Reply.Action == EGHBuildAction::Place ||
             (Reply.Action == EGHBuildAction::Block && Request.BlockTool <= uint8(GH::Building::Block::ETool::Fill))))
            Equipment->ShowGesture(EGHWorkGesture::Place);
        BuildReceipts.Add(Operation, FBuildReceipt{Reply, Request});
        BuildReceipts.Remove(Operation - 64);
    }
    UE_LOG(LogTemp, Display, TEXT("GalaxyHaven building decision player=%s op=%d target=%d kind=%d slot=%d expected=%d terrain=%d result=%d id=%d rev=%d replay=%d"),
        *GetName(), Operation, Request.TargetId, Request.Kind, Request.Slot, Request.Revision, Request.TerrainRevision,
        int32(Reply.Result), Reply.PieceId, Reply.Revision, Reply.bReplay);
    ClientBuildResult(Operation, Reply.PieceId, Reply.Revision, uint8(Reply.Result), Reply.bReplay, Reply.Action, Reply.InventoryRevision, Reply.SiteId);
}

void AGHPlanetCharacter::ClientBuildResult_Implementation(int32 Operation, int32 PieceId, int32 Revision,
    uint8 Result, bool bReplay, EGHBuildAction Action, int32 InventoryRevision, FGuid SiteId)
{
    const auto Status = static_cast<GH::Building::EPlacement>(Result);
    LastBuildReply = {Operation, PieceId, Revision, Status, bReplay, Action, InventoryRevision, SiteId};
    if (!bReplay)
    {
        bRejected = Status != GH::Building::EPlacement::Ready;
        BrushFeedback = GH::Building::PlacementMessage(Status);
        if (!bRejected && Action == EGHBuildAction::Blueprint)
            BrushFeedback = NSLOCTEXT("GHBuilding", "BlueprintDone", "已按蓝图建造");
        if (!bRejected && Action == EGHBuildAction::Rebuild)
            BrushFeedback = NSLOCTEXT("GHBuilding", "RebuildDone", "已补齐原址缺件");
        if (!bRejected && Action == EGHBuildAction::Block)
            BrushFeedback = NSLOCTEXT("GHBuilding", "BlockDone", "积木操作完成");
        if (!bRejected && Action == EGHBuildAction::Dismantle)
            BrushFeedback = NSLOCTEXT("GHBuilding", "Removed", "已拆除");
        if (!bRejected && Action == EGHBuildAction::Clear)
            BrushFeedback = NSLOCTEXT("GHBuilding", "Cleared", "已清理残件");
        if (!bRejected && Action == EGHBuildAction::StrikeJoint)
            BrushFeedback = NSLOCTEXT("GHBuilding", "JointHit", "已命中接头");
        if (!bRejected && (Action == EGHBuildAction::Reinforce || Action == EGHBuildAction::DoorFrame))
            BrushFeedback = NSLOCTEXT("GHBuilding", "Replaced", "墙体改建完成");
        if (!bRejected && Action == EGHBuildAction::Blast)
            BrushFeedback = NSLOCTEXT("GHBuilding", "Blasted", "已爆破");
        if (!bRejected && Action == EGHBuildAction::Winch)
            BrushFeedback = NSLOCTEXT("GHBuilding", "Hooked", "已固定挂点");
        if (!bRejected && Action == EGHBuildAction::Reel)
            BrushFeedback = NSLOCTEXT("GHBuilding", "Reel", "已切换收绳状态");
        if (!bRejected && Action == EGHBuildAction::Release)
            BrushFeedback = NSLOCTEXT("GHBuilding", "Release", "已解除绞盘");
        if (!bRejected && Action == EGHBuildAction::Cut)
            BrushFeedback = NSLOCTEXT("GHBuilding", "CutWall", "已切割墙体");
        if (!bRejected && Action == EGHBuildAction::Patch)
            BrushFeedback = NSLOCTEXT("GHBuilding", "PatchWall", "已修补墙体");
        if (!bRejected && (Action == EGHBuildAction::Line || Action == EGHBuildAction::Fill))
            BrushFeedback = NSLOCTEXT("GHBuilding", "FillGrid", "已铺设墙格");
        if (!bRejected && Action == EGHBuildAction::Erase)
            BrushFeedback = NSLOCTEXT("GHBuilding", "EraseGrid", "已擦除墙格");
        FeedbackUntil = GetWorld()->GetTimeSeconds() + 2.5;
    }
    UE_LOG(LogTemp, Display, TEXT("GalaxyHaven building reply op=%d result=%d id=%d rev=%d replay=%d"),
        Operation, Result, PieceId, Revision, bReplay);
}
