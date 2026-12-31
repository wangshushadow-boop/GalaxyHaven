#include "Building/GHBuildingState.h"
#include "Algo/BinarySearch.h"
#include "Building/GHBuildingGrid.h"
#include "Building/GHBuildGeometry.h"
#include "Building/GHBuildPreview.h"
#include "Building/GHModuleDamage.h"
#include "Building/GHModuleGround.h"
#include "Building/GHPartShape.h"
#include "Building/GHBlockMaterial.h"
#include "Galaxy/GHGalaxyGameState.h"

using namespace GH::Building;

EPlacement UGHBuildingState::BreakJoint(int32 UpperId, int32 LowerId, int32 JointIndex, TFunctionRef<bool()> Authorized)
{
    if (!GetOwner()->HasAuthority() || UpperId <= 0 || LowerId <= 0 || UpperId == LowerId) return EPlacement::Stale;
    const int32 Index = Algo::BinarySearchBy(HomePieces,UpperId,&FPiece::Id);
    if (Index == INDEX_NONE || !HomePieces[Index].Fixed()) return EPlacement::Stale;
    TArray<FGHBrokenFace> Cut;
    int32 Selected = 0;
    if (SelectJoint(HomePieces, HomePieces[Index], JointIndex, Selected, nullptr, &Cut) != EPlacement::Ready ||
        Selected != LowerId || Cut.Num() > FGHBrokenFace::MaxFaces - HomePieces[Index].BrokenFaces.Num())
        return EPlacement::Stale;
    const int32 Lower = Algo::BinarySearchBy(HomePieces,LowerId,&FPiece::Id);
    auto* Scene = ActiveScene();
    if (Lower == INDEX_NONE) return EPlacement::Stale;
    if (!Module::EnsurePart(Scene,HomePieces[Index]) || !Module::EnsurePart(Scene,HomePieces[Lower]))
        return EPlacement::Pending;
    FStructureEdit Edit;
    auto& Next = Edit.Add(Index,HomePieces[Index]);
    if (Cut.IsEmpty()) Next.BrokenSupports.Add(LowerId);
    else Next.BrokenFaces.Append(Cut);
    return ResolveSupports(MoveTemp(Edit), {}, nullptr, Authorized);
}

EPlacement UGHBuildingState::Blast(FVector Center, TFunctionRef<bool()> Authorized)
{
    if (!GetOwner()->HasAuthority()) return EPlacement::Invalid;
    FStructureEdit Edit;
    const double Radius = BlastRadius();
    const auto Status = PlanBlast(HomePieces, Center, Radius, Edit, Grid());
    if (Status != EPlacement::Ready) return Status;
    return CommitFracture(MoveTemp(Edit), Authorized, &Center, Radius);
}

EPlacement UGHBuildingState::CommitFracture(FStructureEdit Edit, TFunctionRef<bool()> Authorized, const FVector* Center, double Radius)
{
    // 新片只在试算表中。按原材减去所有保留片计算粉碎量，脱落的大块不再计入飞屑。
    auto* Scene = ActiveScene();
    double Lost = 0., Wood = 0.;
    for (int32 Row = 0; Row < Edit.Changed.Num(); ++Row)
    {
        const int32 I = Edit.Changed[Row];
        auto& Next = Edit.Pending[Row];
        if (!Edit.ContactIds.Contains(Next.Id)) continue;
        const auto* Old = HomePieces.IsValidIndex(I) ? &HomePieces[I] : nullptr;
        if (Center && Old && !Module::EnsurePart(Scene,*Old)) return EPlacement::Pending;
        if (!Next.bRemoved) Next.Contacts = Module::GroundContacts(*GetWorld(),Next);
        if (!Center) continue;
        const double Delta = (Old ? Old->VolumeCm3() : 0.) - Next.VolumeCm3();
        Lost += Delta;
        if (Block::IsWood(Next.Spec.Material)) Wood += Delta;
    }
    const int32 Changes = Edit.Changed.Num();
    const auto Result = ResolveSupports(MoveTemp(Edit), {}, Center, Authorized);
    if (Result != EPlacement::Ready || !Center) return Result;
    if (auto* State = Cast<AGHGalaxyGameState>(GetOwner()); State && Lost > 0.)
    {
        const double Extent = FMath::Min(Radius,FMath::Pow(Lost,1./3.));
        State->MulticastBlast(*Center,float(Extent),float(FMath::Clamp(Wood/Lost,0.,1.)));
    }
    UE_LOG(LogTemp, Display, TEXT("GalaxyHaven blast center=%s radius=%.1f changes=%d rev=%d"),
        *Center->ToString(), Radius, Changes, BuildRevision);
    return EPlacement::Ready;
}

EPlacement UGHBuildingState::PlanOpening(const FOpening& Cut, TConstArrayView<int32> Members, FStructureEdit* Edit) const
{
    // 动态组从刚体空间回到脱落时的公共坐标，接头和挂点仍使用原材局部坐标。
    if (!Members.IsEmpty() && !HomePieces.IsValidIndex(Members[0])) return EPlacement::Stale;
    const auto Path = Members.IsEmpty() ? Cut : Cut.TransformBy(HomePieces[Members[0]].Pose());
    TOptional<TSet<int32>> Protected;
    auto* Scene = ActiveScene();
    return Geometry::PlanCut(HomePieces,Grid(),Members,Path,Edit,[&](const FPiece& Old)
    {
        if (!Members.IsEmpty()) return EPlacement::Ready;
        if (!Module::EnsurePart(Scene,Old)) return EPlacement::Pending;
        if (!Protected) Protected = ProtectedSupports(*GetWorld());
        if (!Protected->Contains(Old.Id)) return EPlacement::Ready;
#if WITH_DEV_AUTOMATION_TESTS
        if (Edit)
            UE_LOG(LogTemp, Display, TEXT("Drill blocked reason=MillInUse id=%d rev=%d"),Old.Id,BuildRevision);
#endif
        return EPlacement::MillInUse;
    });
}

EPlacement UGHBuildingState::CheckOpening(const FOpening& Cut, int32 GroupId) const
{
    const auto Members = DebrisMembers(GroupId);
    if (GroupId && Members.IsEmpty()) return EPlacement::Stale;
    return PlanOpening(Cut,Members,nullptr);
}

EPlacement UGHBuildingState::Drill(const UGHBuildingBox* Box, int32 TargetId, const FOpening& Cut, TFunctionRef<bool()> Authorized)
{
    if (!GetOwner()->HasAuthority()) return EPlacement::Stale;
    if (Box)
    {
        if (!HomePieces.IsValidIndex(Box->PieceIndex)) return EPlacement::Stale;
        const auto& Part = HomePieces[Box->PieceIndex];
        if (!Part.Fixed() || Part.Id != TargetId || !Part.Owns(Box)) return EPlacement::Stale;
    }
    FStructureEdit Edit;
    const auto Result = PlanOpening(Cut,{},&Edit);
    if (Result != EPlacement::Ready) return Result;
    return CommitFracture(MoveTemp(Edit), Authorized);
}

EPlacement UGHBuildingState::HitModules(int32 Index, FVector Point, int32 Power, double Radius, TFunctionRef<bool()> Authorized)
{
    if (!GetOwner()->HasAuthority() || !HomePieces.IsValidIndex(Index)) return EPlacement::Stale;
    if (Point.ContainsNaN() || !FMath::IsFinite(Radius) || Radius < 0.) return EPlacement::Invalid;
    TArray<int32> Targets;
    if (Radius > 0.)
    {
        if (!Geometry::FindSolidTargets(Grid(),HomePieces,Point,Radius,&Targets)) return EPlacement::Miss;
        if (Targets.Num() > Construction::MaxPieces) return EPlacement::Limit;
    }
    else Targets.Add(Index);

    FStructureEdit Edit;
    TArray<int32> Fractures;
    auto* Scene = ActiveScene();
    for (int32 I : Targets)
    {
        const auto& Old = HomePieces[I];
        if (!Module::EnsurePart(Scene,Old)) return EPlacement::Pending;
        FPiece Hit;
        const auto Status = PlanModuleHit(Old,Power,Hit,GetWorld());
        if (Status != EPlacement::Ready) return Status;
        // 炮击沿用护甲与耐久。击穿后只破坏爆炸球覆盖的部分，单发和燃烧沿用原规则。
        if (Hit.bRemoved && Radius > 0.) Fractures.Add(I);
        else if (Hit.bRemoved || Hit.ModuleDamage != Old.ModuleDamage)
        {
            Edit.Changed.Add(I);
            Edit.Pending.Add(MoveTemp(Hit));
        }
    }
    if (!Fractures.IsEmpty())
    {
        const auto Status = Geometry::BlastParts(HomePieces,Fractures,Point,Radius,Edit);
        if (Status != EPlacement::Ready) return Status;
        return CommitFracture(MoveTemp(Edit), Authorized, &Point, Radius);
    }
    if (Edit.Pending.IsEmpty()) return Authorized() ? EPlacement::Ready : EPlacement::Stale;
    if (Edit.Pending[0].bRemoved) return ResolveSupports(MoveTemp(Edit), {}, nullptr, Authorized);
    return CommitConstruction({.Updated = Edit.Pending}, Authorized);
}
