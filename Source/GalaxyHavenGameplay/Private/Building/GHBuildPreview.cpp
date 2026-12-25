#include "Building/GHBuildPreview.h"
#include "Building/GHModulePlacement.h"
#include "Building/GHBuildGeometry.h"
#include "Building/GHBuildingDebris.h"
#include "Debug/GHDebug.h"
#include "Engine/OverlapResult.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Planet/GHHomeScene.h"
#include "Planet/GHPlanetCharacter.h"

namespace GH::Building
{
    EPlacement PlacementFromTrace(Planet::EBrushResult Result)
    {
        switch (Result)
        {
        case Planet::EBrushResult::Ready: return EPlacement::Ready;
        case Planet::EBrushResult::Blocked: return EPlacement::Blocked;
        case Planet::EBrushResult::TooFar: return EPlacement::TooFar;
        default: return EPlacement::Miss;
        }
    }

    // 仅用于需要放置参数版本的预览。绞盘有独立的代次检查。
    void CapturePlacementVersions(FGHBuildRequest& Request, const AGHGalaxyGameState& State, const UWorld& World)
    {
        Request.Revision = State.GetBuildRevision();
        Request.TerrainRevision = State.GetTerrainRevision();
        Request.PlacementRevision = PlacementVersion(World);
    }
}

GH::Building::EPlacement AGHPlanetCharacter::PreviewBuild(FVector Eye, FVector Aim, GH::Building::EPart Part,
    int32 Turns, GH::Building::FPiece& Plan, FGHBuildRequest& Request, bool bFreeGround, int32 LiftSteps,
    int32 Rotation, int32 PreferredSlot, int32 GuideId, FText* Hint, int32 PreferredLevel, FGHPartSpec Spec) const
{
    using namespace GH::Building;
    Request = {};
    Plan = {};
    if (Hint) *Hint = FText::GetEmpty();
    if (Part > EPart::Module || Part == EPart::Block || (Part != EPart::Module && Spec != FGHPartSpec{}) || Turns < 0 || Turns >= 24 ||
        Rotation < 0 || Rotation >= 24 || PreferredSlot < INDEX_NONE || PreferredSlot > 7 || GuideId < 0 ||
        LiftSteps < 0 || LiftSteps > Tuning(*GetWorld()).MaxLiftSteps) return EPlacement::Invalid;
    FHitResult Hit;
    const auto Ray = PlacementFromTrace(TraceSite(Eye, Aim, Hit));
    if (Ray != EPlacement::Ready) return Ray;
    const auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
    if (!State || !State->HomeTerrain || !State->IsBuildingReady() || State->TerrainRevision < 0) return EPlacement::Stale;

    Request.Eye = Eye;
    Request.Aim = Aim;
    Request.Hit = Hit.ImpactPoint;
    Request.Kind = static_cast<uint8>(Part);
    Request.Turns = static_cast<uint8>(Turns);
    CapturePlacementVersions(Request, *State, *GetWorld());
    Request.bFreeGround = bFreeGround;
    Request.LiftSteps = uint8(LiftSteps);
    if (Part == EPart::Module && (bFreeGround || LiftSteps || PreferredSlot != INDEX_NONE ||
        PreferredLevel != AutoLevel || GuideId)) return EPlacement::Invalid;
    const auto Result = Part == EPart::Module ?
        Module::Preview(*this, State->HomePieces, Hit, Spec, Turns, Plan, Request) :
        GH::Building::Plan(*GetWorld(), GH::Planet::HomeCenter, State->HomePieces,
        Hit, Part, Turns, bFreeGround, LiftSteps, Plan, Request.TargetId, Rotation, PreferredSlot, GuideId, Hint, PreferredLevel);
    Request.Rotation = uint8(Rotation);
    Request.PreferredSlot = PreferredSlot;
    Request.PreferredLevel = PreferredLevel;
    Request.GuideId = GuideId;
    Request.ExpectedRotation = Plan.Rotation;
    Request.Level = Plan.Level;
    Request.HostId = Plan.HostId;
    Request.LinkId = Plan.LinkId;
    if (!Plan.ExtraSupports.IsEmpty())
        Request.SupportDigest = FCrc::MemCrc32(Plan.ExtraSupports.GetData(),Plan.ExtraSupports.Num()*sizeof(int32));
    Request.Spec = Plan.Spec;
    Request.LocalCm = Plan.LocalCm;
    Request.Offset = Plan.Offset;
    Request.Slot = Plan.Slot;
    if (Result != EPlacement::Ready) return Result;
    if (FVector::DistSquared(Plan.Pose().GetLocation(), GetActorLocation()) > FMath::Square(GH::Debug::Read(GetWorld(),EGHParam::Reach)))
        return EPlacement::TooFar;
    if (PreferredLevel != AutoLevel && !IsRoot(Part))
    {
        const auto From = GetActorLocation() + GetActorUpVector() * 50.;
        const auto To = Plan.Pose().GetLocation();
        if (GetWorld()->LineTraceTestByChannel(From, To + (From-To).GetSafeNormal()*2., ECC_Visibility,
            FCollisionQueryParams(SCENE_QUERY_STAT(BuildLevel),true,this))) return EPlacement::Blocked;
    }
    Request.ExpectedFloor = Plan.Floor.GetLocation();
    return EPlacement::Ready;
}

GH::Building::EPlacement AGHPlanetCharacter::PreviewDismantle(FVector Eye, FVector Aim,
    GH::Building::FPiece& Plan, FGHBuildRequest& Request) const
{
    using namespace GH::Building;
    Request = {};
    Plan = {};
    FHitResult Hit;
    const auto Ray = PlacementFromTrace(TraceSite(Eye, Aim, Hit));
    if (Ray != EPlacement::Ready) return Ray;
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
    CapturePlacementVersions(Request, *State, *GetWorld());
    return EPlacement::Ready;
}

GH::Building::EPlacement AGHPlanetCharacter::PreviewJoint(FVector Eye, FVector Aim, int32 JointIndex,
    GH::Building::FPiece& Plan, FGHBuildRequest& Request, FVector* Marker) const
{
    using namespace GH::Building;
    const auto Result = PreviewDismantle(Eye, Aim, Plan, Request);
    if (Result != EPlacement::Ready) return Result;
    if (Request.Action != EGHBuildAction::Dismantle) return EPlacement::NeedPost;
    if (JointIndex < 0) return EPlacement::Invalid;
    Request.Action = EGHBuildAction::StrikeJoint;
    Request.JointIndex = Plan.Kind == EPart::Module && !Plan.LinkId ? 0 : JointIndex;
    const auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
    return SelectJoint(State->GetHomePieces(), Plan, Request.JointIndex, Request.LowerId, Marker);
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
        constexpr double Limit = (Wall::OriginalWidth - Wall::CellWidth) * .5;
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
            NewWall.Level = NewWall.HostId ? Direct->Level + 1 : 0;
            if (!ValidLevel(NewWall.Kind, NewWall.Level)) return EPlacement::Invalid;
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
    CapturePlacementVersions(Request, *State, *GetWorld());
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
        for (const auto& Shape : Wall::Boxes(Plan.Cells, Plan.WallCover))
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
