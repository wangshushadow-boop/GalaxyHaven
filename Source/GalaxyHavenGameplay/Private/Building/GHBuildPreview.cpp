#include "Building/GHBuildPreview.h"
#include "GameToolsSpace.h"
#include "Interaction/GHSiteRay.h"
#include "Building/GHBuildingSync.h"
#include "Debug/GHDebug.h"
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

using GH::Interaction::ESiteResult;

namespace GH::Building
{
    EPlacement PlacementFromTrace(ESiteResult Result)
    {
        switch (Result)
        {
        case ESiteResult::Ready: return EPlacement::Ready;
        case ESiteResult::Blocked: return EPlacement::Blocked;
        case ESiteResult::Pending: return EPlacement::Pending;
        case ESiteResult::TooFar: return EPlacement::TooFar;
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

namespace GH::Building
{
    static EPlacement CheckSite(Interaction::FSiteRay& Ray, const GH::Interaction::FSiteArea& Area, double Margin,
        bool bCommit)
    {
        const auto Result = PlacementFromTrace(Ray.Check(Area, Margin, !Area.Contains(Ray.Eye)));
        if (!bCommit && Ray.bSightReady)
        {
            auto* Sync = Ray.Pawn.GetController()->FindComponentByClass<UGHBuildingSync>();
            if ((!Sync || !Sync->AimAt(Ray.Eye, Ray.Aim, Ray.Limit)) && Result == EPlacement::Ready)
                return EPlacement::Pending;
        }
        return Result;
    }

    static EPlacement TraceConstruction(const AGHPlanetCharacter& Pawn, FVector Eye, FVector Aim,
        FHitResult& Hit, bool bFromBody, int32* SnapTarget, bool bCommit)
    {
        const auto Area = Pawn.Construction().GetBuildArea();
        const double Length = Area.TraceLengthCm(Eye);
        Interaction::FSiteRay Ray(Pawn, Eye, Aim, Hit);
        if (Length <= 0. || Eye.ContainsNaN() || !Ray.Scene || !Ray.Aim.IsNormalized()) return EPlacement::Miss;
        const FVector Relative = Area.Center - Eye;
        if ((Relative - FMath::Max(0., Relative.Dot(Ray.Aim)) * Ray.Aim).SizeSquared() >
            FMath::Square(Area.RadiusCm + Area.PreviewMarginCm)) return EPlacement::TooFar;
        if (!Ray.Cast(Length)) return EPlacement::Miss;
        double Margin = bFromBody ? 1. : Debug::Read(Pawn.GetWorld(), EGHParam::SnapEnter) + 1.;
        if (SnapTarget && TrySnapStockSurface(*Ray.State, Eye, Ray.Aim, Hit.bBlockingHit ? double(Hit.Distance) : Length,
            Ray.Query, Area, *SnapTarget, Hit))
        {
            const FVector Offset = Hit.ImpactPoint - Eye;
            Margin = FMath::Max(Margin, (Offset - Ray.Aim * Offset.Dot(Ray.Aim)).GetAbsMax() + 1.);
        }
        const auto Result = CheckSite(Ray, Area, Margin, bCommit);
        return bFromBody && Result == EPlacement::Ready ? PlacementFromTrace(Ray.CheckBody()) : Result;
    }

    EPlacement TraceHandTool(const AGHPlanetCharacter& Pawn, FVector Eye, FVector Aim, FHitResult& Hit, bool bCommit)
    {
        return TraceConstruction(Pawn, Eye, Aim, Hit, true, nullptr, bCommit);
    }
}

GH::Building::EPlacement UGHConstructionComponent::TracePlacement(FVector Eye, FVector Aim, FHitResult& Hit,
    int32* SnapTarget, bool bCommit) const
{
    return GH::Building::TraceConstruction(Character(), Eye, Aim, Hit, false, SnapTarget, bCommit);
}

TOptional<GH::Building::FStockEdge> GH::Building::ProjectStockEdge(FVector Eye, FVector Aim, FVector Half, double Radius)
{
    // 端面和侧面共用矩形投影，深度与距离都按实际边缘点计算。
    const gametools::building::SnapWindow Window{Radius,Radius,1.,1.};
    TOptional<FStockEdge> Best;
    for (int32 Axis = 0; Axis < 3; ++Axis)
    {
        if (FMath::Abs(Eye[Axis]) <= Half[Axis] || Eye[Axis]*Aim[Axis] >= 0.) continue;
        const auto Flip = [Axis](FVector P) { if (Axis != 2) Swap(P[Axis],P.Z); return P; };
        const auto Edge = gametools::building::project_end(Axes(Flip(Eye)),Axes(Flip(Aim)),Axes(Flip(Half)),
            Eye[Axis] > 0. ? 1 : -1,Window,false);
        if (!Edge) continue;
        const auto Point = Flip(FromAxes(Edge->point));
        const auto Delta = Point-Eye;
        const double Depth = Delta.Dot(Aim);
        const FStockEdge Pick{Point,Depth,(Delta-Aim*Depth).SizeSquared()};
        if (Depth > 0. && Pick.GapSquared <= Radius*Radius && (!Best || Pick.Before(*Best))) Best = Pick;
    }
    return Best;
}

bool GH::Building::TrySnapStockSurface(const AGHGalaxyGameState& State, FVector Eye, FVector Aim, double Length,
    const FCollisionQueryParams& Query, const GH::Interaction::FSiteArea& Area, int32& SnapTarget, FHitResult& Hit)
{
    const int32 Previous = SnapTarget;
    SnapTarget = 0;
    const auto& Structures = State.Planet().Structures();
    if (Length <= 0. || !Structures.IsReady()) return false;
    const auto& Parts = Structures.Pieces();
    const auto HostId = [&](const UGHBuildingBox* Box)
    {
        if (!Box || !Parts.IsValidIndex(Box->PieceIndex)) return 0;
        const auto& P = Parts[Box->PieceIndex];
        return P.Kind == EPart::Module && P.Fixed() && P.Owns(Box) ? P.Id : 0;
    };

    // 直接命中保留真实面和面内坐标，不能被旧目标或相邻端头抢走。
    SnapTarget = HostId(Cast<UGHBuildingBox>(Hit.GetComponent()));
    if (SnapTarget || Parts.IsEmpty()) return false;
    const auto* World = State.GetWorld();
    const auto Settings = Tuning(*World);
    // 选位射线按调参区间吸附，邻件对齐的几何距离不限制准星。
    const double Enter = Settings.SnapEnterCm, Exit = Settings.SnapExitCm;
    if (Enter <= 0.) return false;
    const double Radius = Previous > 0 ? Exit : Enter;
    const double Along = (Area.Center-Eye).Dot(Aim);
    const double Start = FMath::Max(0.,Along-Area.RadiusCm-Radius);
    const double Stop = FMath::Min(Length,Along+Area.RadiusCm+Radius);
    if (Stop <= Start) return false;
    TArray<FOverlapResult> Nearby;
    World->OverlapMultiByObjectType(Nearby,Eye+Aim*((Start+Stop)*.5),FRotationMatrix::MakeFromZ(Aim).ToQuat(),
        FCollisionObjectQueryParams(ECC_WorldDynamic),FCollisionShape::MakeBox(FVector(Radius,Radius,(Stop-Start)*.5)));

    // 同一深度优先贴近准星的实体，再按编号打破平局。旧目标只在小范围内有保留余量。
    TOptional<FStockEdge> Best;
    for (const auto& Match : Nearby)
    {
        const auto* Box = Cast<UGHBuildingBox>(Match.GetComponent());
        const int32 Id = HostId(Box);
        if (!Id) continue;
        const bool bHeld = Id == Previous;
        const double Limit = bHeld ? Exit : Enter;
        const auto& Pose = Box->GetComponentTransform();
        const auto Half = Box->GetUnscaledBoxExtent();
        auto Edge = ProjectStockEdge(Pose.InverseTransformPosition(Eye),
            Pose.InverseTransformVectorNoScale(Aim),Half,Limit);
        if (!Edge || Edge->Depth > Length) continue;
        Edge->Id = Id;
        if (bHeld) Edge->Depth -= Exit-Enter;
        if (Best && !Edge->Before(*Best)) continue;
        // 只向实体内收一毫米，复核首击和施工范围。钻孔、遮挡以及前景地形都不能穿透。
        const FVector Inset = Half-FVector(FMath::Min(.1,Half.GetMin()*.5));
        const auto Probe = Pose.TransformPosition(Edge->Point.BoundToBox(-Inset,Inset));
        FHitResult Verified;
        if (!World->LineTraceSingleByChannel(Verified,Eye,Probe,ECC_Visibility,Query) ||
            Verified.GetComponent() != Box || !Area.Contains(Verified.ImpactPoint)) continue;
        Hit = Verified;
        SnapTarget = Id;
        Best = Edge;
    }
    return SnapTarget != 0;
}

GH::Building::EPlacement UGHConstructionComponent::PreviewDismantle(FVector Eye, FVector Aim,
    GH::Building::FPiece& Plan, FGHBuildRequest& Request, bool bCommit) const
{
    return PreviewTarget(Eye, Aim, Plan, Request, EGHBuildAction::Dismantle, bCommit);
}

GH::Building::EPlacement UGHConstructionComponent::PreviewTarget(FVector Eye, FVector Aim,
    GH::Building::FPiece& Plan, FGHBuildRequest& Request, EGHBuildAction Action, bool bCommit) const
{
    using namespace GH::Building;
    Request = {};
    Plan = {};
    FHitResult Hit;
    const bool bDismantle = Action == EGHBuildAction::Dismantle;
    const auto& Pawn = Character();
    const auto Ray = bDismantle ? TracePlacement(Eye, Aim, Hit, nullptr, bCommit) :
        TraceHandTool(Pawn, Eye, Aim, Hit, bCommit);
    // 超出施工区时预览仍需目标几何画红框，提交直接拒绝。
    if (Ray != EPlacement::Ready && (bCommit || !bDismantle ||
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
    GH::Building::FPiece& Plan, FGHBuildRequest& Request, FVector* Marker, int32* Total, bool bCommit) const
{
    using namespace GH::Building;
    if (Total) *Total = 0;
    const auto Result = PreviewTarget(Eye, Aim, Plan, Request, EGHBuildAction::StrikeJoint, bCommit);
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
    GH::Building::FPiece& Plan, FGHBuildRequest& Request, TArray<int32>* Targets, bool bCommit) const
{
    using namespace GH::Building;
    if (Targets) Targets->Reset();
    // 爆破仍检查角色视线，已脱落的残件不能作为引爆目标。
    const auto Result = PreviewTarget(Eye, Aim, Plan, Request, EGHBuildAction::Blast, bCommit);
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
