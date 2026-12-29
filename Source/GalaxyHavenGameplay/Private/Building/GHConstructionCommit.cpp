#include "Building/GHBuildingState.h"
#include "Algo/BinarySearch.h"
#include "Building/GHAssemblyRefit.h"
#include "Building/GHBuildValidation.h"
#include "Building/GHModuleGround.h"
#include "Building/GHPartShape.h"

using namespace GH::Building;

EPlacement UGHBuildingState::CommitConstruction(FConstructionEdit Edit, TFunctionRef<bool()> Charge)
{
    if (!GetOwner()->HasAuthority() || (Edit.Added.IsEmpty() && Edit.Retired.IsEmpty() &&
        Edit.Kept.IsEmpty() && Edit.Updated.IsEmpty())) return EPlacement::Stale;
    if (Edit.FragmentSourceId && (Edit.Updated.Num() != 1 || Edit.Updated[0].Id != Edit.FragmentSourceId))
        return EPlacement::Invalid;
    auto* Scene = ActiveScene();
    const auto& Pieces = HomePieces;
    FStructureEdit Batch;
    const int32 Count = Edit.Retired.Num()+Edit.Kept.Num()+Edit.Updated.Num()+Edit.Added.Num();
    if (Count > Edit.Added.Num()) Batch.Pending.Reserve(Count);
    Batch.Changed.Reserve(Count);
    Batch.ContactIds.Reserve(Count-Edit.Kept.Num());
    Batch.bRejectDuplicate = !Edit.Added.IsEmpty();
    int32 Previous = INDEX_NONE;
    for (int32 Index : Edit.Retired)
    {
        if (Index <= Previous || !Pieces.IsValidIndex(Index) || !Pieces[Index].Fixed()) return EPlacement::Stale;
        if (!Module::EnsurePart(Scene,Pieces[Index])) return EPlacement::Pending;
        const auto Status = CheckDismantle(*GetWorld(),Pieces[Index]);
        if (Status != EPlacement::Ready) return Status;
        Previous = Index;
        Batch.Add(Index,Pieces[Index]).bRemoved = true;
        Batch.ContactIds.Add(Pieces[Index].Id);
    }
    for (const auto& P : Edit.Kept)
    {
        const int32 Index = Algo::BinarySearchBy(Pieces,P.Id,&FPiece::Id);
        if (Index == INDEX_NONE || !Pieces[Index].Fixed()) return EPlacement::Stale;
        Batch.Add(Index,Pieces[Index]).AssemblyPath = P.AssemblyPath;
    }
    for (const auto& P : Edit.Updated)
    {
        const int32 Index = Algo::BinarySearchBy(Pieces,P.Id,&FPiece::Id);
        if (Index == INDEX_NONE || !Pieces[Index].Fixed() || !P.Fixed() || !Validation::ValidPlacement(P))
            return EPlacement::Stale;
        const auto& Old = Pieces[Index];
        if (P.FloorId != Old.FloorId)
        {
            if (!GH::Building::Blueprint::MayReanchor(Old,P)) return EPlacement::Stale;
        }
        else if (!P.Floor.Equals(Old.Floor)) return EPlacement::Stale;
        if (P.Rotation != Old.Rotation ||
            P.Spec.Shape != Old.Spec.Shape || P.Spec.Material != Old.Spec.Material ||
            P.Spec.StartCm < Old.Spec.StartCm || Module::EndCm(P.Spec)>Module::EndCm(Old.Spec)) return EPlacement::Stale;
        if (!P.SameGeometry(Old) || !P.Pose().Equals(Old.Pose()))
        {
            // 改组可能迁移原件，旧址和新址须同时可用。只改分组或耐久不改变占位。
            if (!Module::EnsurePart(Scene,Old) || !Module::EnsurePart(Scene,P)) return EPlacement::Pending;
            const auto Status = CheckDismantle(*GetWorld(),Old);
            if (Status != EPlacement::Ready) return Status;
            Batch.bRejectDuplicate = true;
        }
        Batch.Add(Index,P);
        Batch.ContactIds.Add(P.Id);
    }
    for (int32 N = 0; N < Edit.Added.Num(); ++N)
    {
        const auto& P = Edit.Added[N];
        if (!P.Fixed() || P.Body.IsValid() || !Validation::ValidPlacement(P)) return EPlacement::Stale;
        if (!Module::EnsurePart(Scene,P)) return EPlacement::Pending;
        Batch.Changed.Add(Pieces.Num()+N);
        Batch.ContactIds.Add(P.Id);
        if (Edit.FragmentSourceId) Batch.FragmentSources.Add(P.Id,Edit.FragmentSourceId);
    }
    // 纯新增直接接管整批，混合改建按旧件在前的槽位顺序移交。扣料仍在实体准备完成后执行。
    if (Batch.Pending.IsEmpty()) Batch.Pending = MoveTemp(Edit.Added);
    else Batch.Pending.Append(MoveTemp(Edit.Added));
    return ResolveSupports(MoveTemp(Batch), {}, nullptr, Charge);
}
