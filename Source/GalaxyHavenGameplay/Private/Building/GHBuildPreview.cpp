#include "Building/GHBuildPreview.h"
#include "GameToolsSpace.h"
#include <gametools/building/projection.hpp>
#include "Algo/BinarySearch.h"
#include "Building/GHModuleGround.h"
#include "Building/GHModulePlacement.h"
#include "Inventory/GHInventoryComponent.h"
#include "Building/GHBuildGeometry.h"
#include "Building/GHBuildingGrid.h"
#include "Building/GHBuildingDebris.h"
#include "Engine/OverlapResult.h"
#include "Engine/World.h"
#include "GameFramework/Controller.h"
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
        case Planet::EBrushResult::Pending: return EPlacement::Pending;
        case Planet::EBrushResult::TooFar: return EPlacement::TooFar;
        default: return EPlacement::Miss;
        }
    }

    // 挂点也需复核这三项版本，收绳和松绳只核对绞盘代次。
    void CapturePlacementVersions(FGHBuildRequest& Request, const AGHGalaxyGameState& State, const UWorld& World)
    {
        Request.Revision = State.Planet().Structures().Revision();
        Request.TerrainRevision = State.Planet().Revision();
        Request.CoverageGeneration = State.Planet().LocalCoverage();
        Request.PlacementRevision = PlacementVersion(World);
    }
}

GH::Building::EPlacement UGHConstructionComponent::TracePlacement(FVector Eye, FVector Aim, FHitResult& Hit,
    int32& SnapEnd) const
{
    return GH::Building::PlacementFromTrace(Character().TraceSite(Eye,Aim,Hit,
        AGHPlanetCharacter::ESiteTrace::Construction,&SnapEnd));
}

bool GH::Building::TrySnapStockEnd(const AGHGalaxyGameState& State, FVector Eye, FVector Aim, double Length,
    const FCollisionQueryParams& Query, const FBuildArea& Area, int32& SnapEnd, FHitResult& Hit)
{
    const int32 Previous = SnapEnd;
    SnapEnd = 0;
    if (Length <= 0. || !State.Planet().Structures().IsReady()) return false;
    const auto* World = State.GetWorld();
    const auto& Parts = State.Planet().Structures().Pieces();
    const auto Settings = Tuning(*World);
    // 两米处沿用配置半径，远处按视角放大，最多四倍，避免远景吸附横跨整栋建筑。
    const gametools::building::SnapWindow Window{Settings.SnapEnterCm,Settings.SnapExitCm,200.,4.};
    const double Radius = Window.radius(Length,Previous != 0);
    if (Radius <= 0. || Parts.IsEmpty()) return false;
    const auto HostOf = [&](const UPrimitiveComponent* Component) -> const FPiece*
    {
        const auto* Box = Cast<UGHBuildingBox>(Component);
        if (!Box || !Parts.IsValidIndex(Box->PieceIndex)) return nullptr;
        const auto& Host = Parts[Box->PieceIndex];
        return Host.Kind == EPart::Module && Host.Fixed() && Host.Owns(Box) ? &Host : nullptr;
    };

    const auto Select = [&](const FPiece& Host, const FTransform& Pose, int32 Sign, const FHitResult* Probe)
    {
        const auto& Surface = Probe ? *Probe : Hit;
        const FVector Normal = Pose.GetUnitAxis(EAxis::Z)*Sign;
        const double Facing = Normal.Dot(Surface.ImpactNormal);
        const bool bCap = Facing > 1.-1.e-6;
        const double Half = Host.Extent().Z;
        const double Gap = Half-Sign*Pose.InverseTransformPosition(Surface.ImpactPoint).Z;
        if (bCap)
        {
            if (Gap > Module::ContactToleranceCm) return false;
        }
        else
        {
            // 侧面越过末格中心后才能切到端头。回退时保留缓冲，始终能选回末格。
            if (Gap > Module::PitchCm || FMath::Abs(Facing) > 1.e-6) return false;
            const auto Grid = Module::SideGrid(Host.Spec);
            const double Last = Half-(Sign > 0 ? Grid.Y : -Grid.X);
            if (!Window.at_edge(Gap,Last,Previous == Sign*Host.Id)) return false;
        }
        const FVector Tip(0.,0.,Sign*Half);
        const FVector Center = Pose.TransformPosition(Tip);
        if (!Host.ContainsLocal(Tip) || !Area.Contains(Center) || !Area.Contains(Surface.Location)) return false;
        // 上下接长的内部接缝不能抢走侧面焦点。只查端心外侧所在的小范围。
        const FVector Beyond = Center+Normal*(2.*Module::ContactToleranceCm);
        if (FBuildingGrid::OccupiedAt(State.Planet().Structures().Grid(),Parts,Beyond,Host.Id)) return false;
        // 直接命中端面时保留面内坐标，横梁仍可沿端面滑动。只有越棱和补射才取端心。
        if (Probe || !bCap)
        {
            if (Probe) Hit = *Probe;
            Hit.ImpactPoint = Center;
            Hit.ImpactNormal = Normal;
        }
        SnapEnd = Sign*Host.Id;
        return true;
    };
    const auto* Direct = HostOf(Hit.GetComponent());
    if (Direct)
    {
        const auto Pose = Direct->Pose();
        const int32 Sign = Pose.InverseTransformPosition(Hit.ImpactPoint).Z > 0. ? 1 : -1;
        if (Select(*Direct,Pose,Sign,nullptr)) return true;
        if (!Previous || Previous == Direct->Id || Previous == -Direct->Id) return false;
    }

    // 只在施工球所占的深度范围内查端头，投影和首击仍从真实眼位计算。
    const double Along = (Area.Center-Eye).Dot(Aim);
    const double Start = FMath::Max(0.,Along-Area.RadiusCm-Module::PitchCm);
    const double Stop = FMath::Min(Length,Along+Area.RadiusCm+Module::PitchCm);
    if (Stop <= Start) return false;
    TArray<FOverlapResult> Nearby;
    World->OverlapMultiByObjectType(Nearby,Eye+Aim*((Start+Stop)*.5),FRotationMatrix::MakeFromZ(Aim).ToQuat(),
        FCollisionObjectQueryParams(ECC_WorldDynamic),FCollisionShape::MakeBox(FVector(Radius,Radius,(Stop-Start)*.5)));
    double Best = DBL_MAX, Depth = DBL_MAX;
    for (const auto& Match : Nearby)
    {
        const auto* Host = HostOf(Match.GetComponent());
        if (!Host) continue;
        const auto Pose = Host->Pose();
        const auto LocalEye = Pose.InverseTransformPosition(Eye);
        const auto LocalAim = Pose.InverseTransformVectorNoScale(Aim);
        const auto Half = Host->Extent();
        for (const int32 Sign : {-1,1})
        {
            const bool bHeld = Previous == Sign*Host->Id;
            // 越过前墙后即使射线打到后墙，前墙端头仍可保留到退出阈值。同排直接命中优先。
            if (Direct && !bHeld) continue;
            const auto End = gametools::building::project_end(Axes(LocalEye),Axes(LocalAim),Axes(Half),
                Sign,Window,bHeld);
            if (!End || End->depth > Length-(Direct ? Module::PitchCm : 0.) || End->score > Best) continue;
            if (End->score == Best && (End->depth > Depth ||
                (End->depth == Depth && Host->Id >= FMath::Abs(SnapEnd)))) continue;
            // 仰视时朝近棱内侧补射，避免射向端心先打到杆身。仍须首先命中同一实体。
            constexpr double Edge = Module::HalfWidth-.1;
            const FVector Near = Sign*LocalEye.Z < Half.Z ? LocalEye : FromAxes(End->point);
            const FVector Probe(FMath::Clamp(Near.X,-Edge,Edge),FMath::Clamp(Near.Y,-Edge,Edge),
                Sign*(Half.Z-FMath::Min(.1,Half.Z*.5)));
            FHitResult Verified;
            if (!World->LineTraceSingleByChannel(Verified,Eye,Pose.TransformPosition(Probe),ECC_Visibility,Query) ||
                HostOf(Verified.GetComponent()) != Host || !Select(*Host,Pose,Sign,&Verified)) continue;
            Best = End->score;
            Depth = End->depth;
        }
    }
    return SnapEnd != 0;
}

GH::Building::EPlacement UGHConstructionComponent::PreviewDismantle(FVector Eye, FVector Aim,
    GH::Building::FPiece& Plan, FGHBuildRequest& Request) const
{
    return PreviewTarget(Eye, Aim, Plan, Request, EGHBuildAction::Dismantle);
}

GH::Building::EPlacement UGHConstructionComponent::PreviewTarget(FVector Eye, FVector Aim,
    GH::Building::FPiece& Plan, FGHBuildRequest& Request, EGHBuildAction Action) const
{
    using namespace GH::Building;
    Request = {};
    Plan = {};
    FHitResult Hit;
    using ESiteTrace = AGHPlanetCharacter::ESiteTrace;
    const auto Mode = Action == EGHBuildAction::Dismantle ? ESiteTrace::Construction : ESiteTrace::Tool;
    const auto& Pawn = Character();
    const auto Ray = PlacementFromTrace(Pawn.TraceSite(Eye, Aim, Hit, Mode));
    // 超出施工区时客户端仍需目标几何画红框，服务端直接拒绝。
    if (Ray != EPlacement::Ready && (Pawn.HasAuthority() || Mode != ESiteTrace::Construction ||
        Ray != EPlacement::TooFar || !Hit.bBlockingHit)) return Ray;
    const auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
    if (!State || !State->Planet().Terrain() || !State->Planet().Structures().IsReady() || State->Planet().Revision() < 0) return EPlacement::Stale;
    if (const auto* Box = Cast<UGHBuildingBox>(Hit.GetComponent()))
    {
        if (!State->Planet().Structures().Pieces().IsValidIndex(Box->PieceIndex)) return EPlacement::Miss;
        const auto& Target = State->Planet().Structures().Pieces()[Box->PieceIndex];
        if (!Target.Fixed() || !Target.Owns(Box)) return EPlacement::Stale;
        if (Ray == EPlacement::Ready && !Module::EnsurePart(State->Planet().Scene(),Target))
            return EPlacement::Pending;
        Plan = Target;
        Request.Action = EGHBuildAction::Dismantle;
    }
    else if (const auto* Group = Cast<AGHBuildingDebris>(Hit.GetActor()); Group && Group->IsActiveGroup())
    {
        // 清理按整组结算，几何和返料由各成员提供。
        if (Group->GetMembers().IsEmpty()) return EPlacement::Stale;
        Plan.Id = Plan.GroupId = Group->GetGroupId();
        Plan.Kind = Group->GetMembers()[0].Kind;
        Request.GroupId = Plan.GroupId;
        Request.Action = EGHBuildAction::Clear;
    }
    else return EPlacement::Miss;
    Request.Eye = Eye;
    Request.Aim = Aim;
    Request.Hit = Hit.ImpactPoint;
    if (auto* OwnerPC = Pawn.GetController())
        if (auto* Bag = OwnerPC->FindComponentByClass<UGHInventoryComponent>())
            Request.InventoryRevision = Bag->GetSnapshot().Revision;
    Request.TargetId = Plan.Id;
    Request.Kind = uint8(Plan.Kind);
    CapturePlacementVersions(Request, *State, *GetWorld());
    return Ray;
}

GH::Building::EPlacement UGHConstructionComponent::PreviewJoint(FVector Eye, FVector Aim, int32 JointIndex,
    GH::Building::FPiece& Plan, FGHBuildRequest& Request, FVector* Marker, int32* Total) const
{
    using namespace GH::Building;
    if (Total) *Total = 0;
    const auto Result = PreviewTarget(Eye, Aim, Plan, Request, EGHBuildAction::StrikeJoint);
    if (Result != EPlacement::Ready) return Result;
    const auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
    if (Request.Action != EGHBuildAction::Dismantle)
    {
        // 残件不可断接头，但工具仍按根件局部接面数保留轮换序号。
        const auto Members = State->Planet().Structures().DebrisMembers(Plan.GroupId);
        if (!Members.IsEmpty())
        {
            Plan = State->Planet().Structures().Pieces()[Members[0]];
            Plan.Floor = FTransform::Identity;
            Plan.FloorId = 0;
            if (Total) *Total = JointCount(State->Planet().Structures().Pieces(),Plan);
        }
        return EPlacement::NeedPost;
    }
    if (!Total && JointIndex < 0) return EPlacement::Invalid;
    Request.Action = EGHBuildAction::StrikeJoint;
    Request.JointIndex = FMath::Max(0,JointIndex);
    const auto& Parts = State->Planet().Structures().Pieces();
    const auto Selected = SelectJoint(Parts,Plan,Request.JointIndex,Request.LowerId,Marker,nullptr,Total);
    if (Total && Request.JointIndex >= *Total) Request.JointIndex = 0;
    if (Selected == EPlacement::Ready)
    {
        const int32 Lower = Algo::BinarySearchBy(Parts,Request.LowerId,&FPiece::Id);
        if (Lower == INDEX_NONE) return EPlacement::Stale;
        if (!Module::EnsurePart(State->Planet().Scene(),Parts[Lower])) return EPlacement::Pending;
    }
    return Selected;
}

GH::Building::EPlacement UGHConstructionComponent::PreviewBlast(FVector Eye, FVector Aim,
    GH::Building::FPiece& Plan, FGHBuildRequest& Request, TArray<int32>* Targets) const
{
    using namespace GH::Building;
    if (Targets) Targets->Reset();
    // 爆破仍检查角色视线，已脱落的残件不能作为引爆目标。
    const auto Result = PreviewTarget(Eye, Aim, Plan, Request, EGHBuildAction::Blast);
    if (Result != EPlacement::Ready) return Result;
    if (Request.Action != EGHBuildAction::Dismantle)
    {
        Request = {};
        Plan = {};
        return EPlacement::Miss;
    }
    Request.Action = EGHBuildAction::Blast;
    const auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
    const auto& Structures = State->Planet().Structures();
    const double Radius = Structures.BlastRadius();
    if (Radius <= 0 || !FMath::IsFinite(Radius)) return EPlacement::Stale;
    auto* Scene = State->Planet().Scene();
    if (!Scene || !Scene->EnsureArea(FBox::BuildAABB(Request.Hit,FVector(Radius)),Module::ContactToleranceCm))
        return EPlacement::Pending;
    const auto& Parts = Structures.Pieces();
    if (!Geometry::FindSolidTargets(Structures.Grid(),Parts,Request.Hit,Radius,Targets)) return EPlacement::NoChange;
    if (Targets)
    {
        bool bReady = true;
        for (int32& Index : *Targets)
        {
            const auto& Part = Parts[Index];
            if (!Module::EnsurePart(Scene,Part)) bReady = false;
            Index = Part.Id;
        }
        if (!bReady)
        {
            Targets->Reset();
            return EPlacement::Pending;
        }
    }
    return EPlacement::Ready;
}
