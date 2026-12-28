#include "Building/GHBuildPreview.h"
#include "Algo/BinarySearch.h"
#include "Building/GHModuleGround.h"
#include "Building/GHModulePlacement.h"
#include "Building/GHStockSolid.h"
#include "Inventory/GHInventoryComponent.h"
#include "Building/GHBuildGeometry.h"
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
        Request.Revision = State.Structures().Revision();
        Request.TerrainRevision = State.Home().Revision();
        Request.PlacementRevision = PlacementVersion(World);
    }
}

namespace
{
    using namespace GH::Building;

    // 不改变通用瞄准射线。只有建造会把靠近端头的侧面命中提升为端面中心。
    bool SnapStockEnd(const FPiece& Host, FHitResult& Hit, double Range, bool bPreferEnd = true)
    {
        const auto Pose = Host.Pose();
        const double Z = Pose.InverseTransformPosition(Hit.ImpactPoint).Z;
        const double Half = Module::SpanCm(Host.Spec)*.5;
        if (FMath::IsNearlyZero(Z) || FMath::Abs(Half-FMath::Abs(Z)) > Range+Module::ContactToleranceCm)
            return false;
        const double Sign = FMath::Sign(Z);
        if (FMath::Abs(Pose.GetUnitAxis(EAxis::Z).Dot(Hit.ImpactNormal)) < 1.-1.e-6)
        {
            // 端头吸附不能覆盖侧面首末格的中心，截短件也沿用自身留下的格点。
            if (!bPreferEnd || Half <= Module::HalfWidth) return false;
            Module::Solid::FGrid Cells;
            Module::Solid::Anchors(Host.Spec,1,Cells);
            const double Last = Sign > 0. ? Cells.Last().Z : Cells[0].Z;
            if (Sign*(Z-Last) <= Module::ContactToleranceCm) return false;
        }
        const FVector Tip(0.,0.,Sign*Half);
        if (!Host.ContainsLocal(Tip)) return false;
        Hit.ImpactPoint = Pose.TransformPosition(Tip);
        Hit.ImpactNormal = Pose.GetUnitAxis(EAxis::Z)*Sign;
        return true;
    }
}

GH::Building::EPlacement UGHConstructionComponent::TracePlacement(FVector Eye, FVector Aim, FHitResult& Hit,
    bool bFreeAlign, bool bPreferEnd) const
{
    using namespace GH::Building;
    const auto& Pawn = Character();
    constexpr auto Mode = AGHPlanetCharacter::ESiteTrace::Construction;
    const auto Ray = PlacementFromTrace(Pawn.TraceSite(Eye,Aim,Hit,Mode));
    const auto* World = GetWorld();
    if (Ray == EPlacement::Pending || bFreeAlign || !World || !Aim.IsNormalized()) return Ray;
    const auto Area = GetBuildArea();
    if (!Area.Contains(Eye)) return Ray;
    const auto* State = World->GetGameState<AGHGalaxyGameState>();
    if (!State || !State->Structures().IsReady()) return Ray;
    const auto& Parts = State->Structures().Pieces();
    const double Range = Tuning(*World).SnapEnterCm;
    if (Range <= 0. || Parts.IsEmpty()) return Ray;
    const auto HostOf = [&](const UPrimitiveComponent* Component) -> const FPiece*
    {
        const auto* Box = Cast<UGHBuildingBox>(Component);
        if (!Box || !Parts.IsValidIndex(Box->PieceIndex)) return nullptr;
        const auto& Host = Parts[Box->PieceIndex];
        return Host.Kind == EPart::Module && Host.Fixed() && Host.Owns(Box) ? &Host : nullptr;
    };
    // 直接指向的方材优先，不能被旁边另一根的端点抢走。
    if (const auto* Host = HostOf(Hit.GetComponent()))
    {
        if (SnapStockEnd(*Host,Hit,Range,bPreferEnd) && Ray == EPlacement::Ready && !Area.Contains(Hit.ImpactPoint))
            return EPlacement::TooFar;
        return Ray;
    }

    // 略过端头时只查第一处遮挡之前的窄区域。候选必须落在方材截面向外延伸的短柱内。
    const double Length = Hit.bBlockingHit ? Hit.Distance : Area.TraceLengthCm();
    if (Length <= 0.) return Ray;
    const FVector Delta = Aim*Length;
    const double Radius = Range+Module::ContactToleranceCm;
    TArray<FOverlapResult> Nearby;
    World->OverlapMultiByObjectType(Nearby,Eye+Delta*.5,FRotationMatrix::MakeFromZ(Aim).ToQuat(),
        FCollisionObjectQueryParams(ECC_WorldDynamic),FCollisionShape::MakeBox(FVector(Radius,Radius,Length*.5)));
    double Best = DBL_MAX;
    int32 BestId = MAX_int32;
    FHitResult BestHit;
    auto Result = Ray;
    for (const auto& Match : Nearby)
    {
        const auto* Host = HostOf(Match.GetComponent());
        if (!Host) continue;
        const auto Pose = Host->Pose();
        const FVector LocalEye = Pose.InverseTransformPosition(Eye);
        const FVector LocalDelta = Pose.InverseTransformVectorNoScale(Delta);
        const double Half = Module::SpanCm(Host->Spec)*.5;
        for (const double Sign : {-1.,1.})
        {
            const FVector Tip(0.,0.,Sign*Half);
            const FVector Center = Tip+FVector(0.,0.,Sign*Range*.5);
            const FVector Extent(Module::HalfWidth,Module::HalfWidth,Range*.5);
            if (!FMath::LineBoxIntersection(FBox(Center-Extent,Center+Extent),LocalEye,LocalEye+LocalDelta,LocalDelta) ||
                !Host->ContainsLocal(Tip)) continue;
            const FVector ToTip = Pose.TransformPosition(Tip)-Eye;
            const double Along = ToTip.Dot(Aim);
            if (Along <= 0. || Along > Length) continue;
            const double Score = (ToTip-Aim*Along).SizeSquared();
            if (Score > Best || (Score == Best && Host->Id >= BestId)) continue;

            // 端头补射也从相机出发，复核首个命中面和施工距离。
            constexpr double Edge = Module::HalfWidth-.1;
            const FVector Probe(FMath::Clamp(LocalEye.X,-Edge,Edge),FMath::Clamp(LocalEye.Y,-Edge,Edge),
                Sign*(Half-FMath::Min(.1,Half*.5)));
            FHitResult Verified;
            const FVector ProbeAim = (Pose.TransformPosition(Probe)-Eye).GetSafeNormal();
            auto Status = PlacementFromTrace(Pawn.TraceSite(Eye,ProbeAim,Verified,Mode));
            if (Status == EPlacement::Pending)
            {
                Hit = {};
                return Status;
            }
            if (!Verified.bBlockingHit || HostOf(Verified.GetComponent()) != Host ||
                !SnapStockEnd(*Host,Verified,Range) || !Verified.ImpactPoint.Equals(Eye+ToTip,.01)) continue;
            if (Status == EPlacement::Ready && !Area.Contains(Verified.ImpactPoint))
                Status = EPlacement::TooFar;
            BestHit = Verified;
            Result = Status;
            Best = Score;
            BestId = Host->Id;
        }
    }
    if (BestId != MAX_int32) Hit = BestHit;
    return Result;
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
    if (!State || !State->Home().Terrain() || !State->Structures().IsReady() || State->Home().Revision() < 0) return EPlacement::Stale;
    if (const auto* Box = Cast<UGHBuildingBox>(Hit.GetComponent()))
    {
        if (!State->Structures().Pieces().IsValidIndex(Box->PieceIndex)) return EPlacement::Miss;
        const auto& Target = State->Structures().Pieces()[Box->PieceIndex];
        if (!Target.Fixed() || !Target.Owns(Box)) return EPlacement::Stale;
        if (Ray == EPlacement::Ready && !Module::EnsurePart(State->Home().Scene(),Target))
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
        const auto Members = State->Structures().DebrisMembers(Plan.GroupId);
        if (!Members.IsEmpty())
        {
            Plan = State->Structures().Pieces()[Members[0]];
            Plan.Floor = FTransform::Identity;
            Plan.FloorId = 0;
            if (Total) *Total = JointCount(State->Structures().Pieces(),Plan);
        }
        return EPlacement::NeedPost;
    }
    if (!Total && JointIndex < 0) return EPlacement::Invalid;
    Request.Action = EGHBuildAction::StrikeJoint;
    Request.JointIndex = FMath::Max(0,JointIndex);
    const auto& Parts = State->Structures().Pieces();
    const auto Selected = SelectJoint(Parts,Plan,Request.JointIndex,Request.LowerId,Marker,nullptr,Total);
    if (Total && Request.JointIndex >= *Total) Request.JointIndex = 0;
    if (Selected == EPlacement::Ready)
    {
        const int32 Lower = Algo::BinarySearchBy(Parts,Request.LowerId,&FPiece::Id);
        if (Lower == INDEX_NONE) return EPlacement::Stale;
        if (!Module::EnsurePart(State->Home().Scene(),Parts[Lower])) return EPlacement::Pending;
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
    const auto& Structures = State->Structures();
    const double Radius = Structures.BlastRadius();
    if (Radius <= 0 || !FMath::IsFinite(Radius)) return EPlacement::Stale;
    auto* Scene = State->Home().Scene();
    if (!Scene || !Scene->EnsureArea(FBox::BuildAABB(Request.Hit,FVector(Radius)),Module::ContactToleranceCm))
        return EPlacement::Pending;
    const auto& Parts = Structures.Pieces();
    if (!Geometry::FindBlastTargets(Structures.Grid(),Parts,Request.Hit,Radius,Targets)) return EPlacement::NoChange;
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
