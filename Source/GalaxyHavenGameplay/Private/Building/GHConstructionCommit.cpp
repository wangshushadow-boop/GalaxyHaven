#include "Building/GHBuildingState.h"
#include "Algo/BinarySearch.h"
#include "Building/GHAssemblyRefit.h"
#include "Building/GHBuildValidation.h"
#include "Building/GHPartShape.h"

using namespace GH::Building;

bool UGHBuildingState::CommitConstruction(FConstructionEdit Edit, TFunctionRef<bool()> Charge)
{
    if (!GetOwner()->HasAuthority() || (Edit.Added.IsEmpty() && Edit.Retired.IsEmpty() &&
        Edit.Kept.IsEmpty() && Edit.Updated.IsEmpty())) return false;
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
        if (Index <= Previous || !Pieces.IsValidIndex(Index) || !Pieces[Index].Fixed() ||
            CheckDismantle(*GetWorld(),Pieces[Index]) != EPlacement::Ready)
            return false;
        Previous = Index;
        Batch.Add(Index,Pieces[Index]).bRemoved = true;
        Batch.ContactIds.Add(Pieces[Index].Id);
    }
    for (const auto& P : Edit.Kept)
    {
        const int32 Index = Algo::BinarySearchBy(Pieces,P.Id,&FPiece::Id);
        if (Index == INDEX_NONE || !Pieces[Index].Fixed()) return false;
        Batch.Add(Index,Pieces[Index]).AssemblyPath = P.AssemblyPath;
    }
    for (const auto& P : Edit.Updated)
    {
        const int32 Index = Algo::BinarySearchBy(Pieces,P.Id,&FPiece::Id);
        if (Index == INDEX_NONE || !Pieces[Index].Fixed() || !P.Fixed() || !Validation::ValidPlacement(P))
            return false;
        const auto& Old = Pieces[Index];
        if (P.FloorId != Old.FloorId)
        {
            if (!GH::Building::Blueprint::MayReanchor(Old,P)) return false;
        }
        else if (!P.Floor.Equals(Old.Floor)) return false;
        if (P.Rotation != Old.Rotation ||
            P.Spec.Shape != Old.Spec.Shape || P.Spec.Material != Old.Spec.Material ||
            P.Spec.StartCm < Old.Spec.StartCm || Module::EndCm(P.Spec)>Module::EndCm(Old.Spec)) return false;
        if (P.Spec != Old.Spec || !P.Pose().Equals(Old.Pose()) || P.Drill != Old.Drill)
        {
            if (CheckDismantle(*GetWorld(),Old) != EPlacement::Ready) return false;
            Batch.bRejectDuplicate = true;
        }
        Batch.Add(Index,P);
        Batch.ContactIds.Add(P.Id);
    }
    for (int32 N = 0; N < Edit.Added.Num(); ++N)
    {
        const auto& P = Edit.Added[N];
        if (!P.Fixed() || P.Body.IsValid() || !Validation::ValidPlacement(P)) return false;
        Batch.Changed.Add(Pieces.Num()+N);
        Batch.ContactIds.Add(P.Id);
    }
    // 纯新增直接接管整批，混合改建按旧件在前的槽位顺序移交。扣料仍在实体准备完成后执行。
    if (Batch.Pending.IsEmpty()) Batch.Pending = MoveTemp(Edit.Added);
    else Batch.Pending.Append(MoveTemp(Edit.Added));
    return ResolveSupports(MoveTemp(Batch), {}, nullptr, Charge);
}
