#include "Building/GHBuildingState.h"
#include "Building/GHBuildBaseline.h"
#include "Building/GHAssemblyRefit.h"
#include "Building/GHBuildValidation.h"
#include "Building/GHPartShape.h"
#include "Building/GHSupportIndex.h"

using namespace GH::Building;

bool UGHBuildingState::CommitConstruction(FConstructionEdit Edit, TFunctionRef<bool()> Charge)
{
    if (!GetOwner()->HasAuthority() || (Edit.Added.IsEmpty() && Edit.Retired.IsEmpty() &&
        Edit.Kept.IsEmpty() && Edit.Updated.IsEmpty())) return false;
    const auto& Pieces = HomePieces;
    int32 Previous = INDEX_NONE;
    for (int32 Index : Edit.Retired)
    {
        if (Index <= Previous || !Pieces.IsValidIndex(Index) || !Pieces[Index].Fixed() ||
            CheckDismantle(*GetWorld(),Pieces[Index]) != EPlacement::Ready)
            return false;
        Previous = Index;
    }
    // 在单一副本上同时检查撤下、新装和同 ID 修改。残件准备与扣款在 ResolveSupports 中只提交一次。
#if WITH_DEV_AUTOMATION_TESTS
    Baseline::FStage CopyTime(&Baseline::FSample::Copy);
#endif
    auto Model = Pieces;
#if WITH_DEV_AUTOMATION_TESTS
    CopyTime.Stop(Model.Num());
#endif
    TArray<int32> Indices, ChangedIds;
    bool bGeometryChanged = !Edit.Added.IsEmpty();
    TMap<int32,int32> Fixed;
    if (Edit.Kept.Num() || Edit.Updated.Num())
        for (int32 I = 0; I < Model.Num(); ++I)
            if (Model[I].Fixed()) Fixed.Add(Model[I].Id,I);
    for (int32 Index : Edit.Retired)
    {
        auto& P = Model[Index];
        P.bRemoved = true;
        Fixed.Remove(P.Id);
        Indices.Add(Index);
        ChangedIds.Add(P.Id);
    }
    for (const auto& P : Edit.Kept)
    {
        int32 Index;
        if (!Fixed.RemoveAndCopyValue(P.Id,Index)) return false;
        Model[Index].AssemblyPath = P.AssemblyPath;
        Indices.Add(Index);
    }
    bool bReanchored = false;
    for (const auto& P : Edit.Updated)
    {
        int32 Index;
        if (!Fixed.RemoveAndCopyValue(P.Id,Index) || !P.Fixed() || !Validation::ValidPlacement(P)) return false;
        auto& Old = Model[Index];
        if (P.FloorId != Old.FloorId)
        {
            if (!GH::Building::Blueprint::MayReanchor(Old,P)) return false;
            bReanchored = true;
        }
        else if (!P.Floor.Equals(Old.Floor)) return false;
        if (P.Rotation != Old.Rotation ||
            P.Spec.Shape != Old.Spec.Shape || P.Spec.Material != Old.Spec.Material ||
            P.Spec.StartCm < Old.Spec.StartCm || Module::EndCm(P.Spec)>Module::EndCm(Old.Spec)) return false;
        if (P.Spec != Old.Spec || !P.Pose().Equals(Old.Pose()) || P.Drill != Old.Drill)
        {
            if (CheckDismantle(*GetWorld(),Old) != EPlacement::Ready) return false;
            bGeometryChanged = true;
        }
        Old = P;
        Indices.Add(Index);
        ChangedIds.Add(P.Id);
    }
    for (const auto& P : Edit.Added)
    {
        if (!P.Fixed() || P.Body.IsValid() || !Validation::ValidPlacement(P) ||
            (Model.Num() && P.Id<=Model.Last().Id)) return false;
        Indices.Add(Model.Add(P));
        ChangedIds.Add(P.Id);
    }
    if (bReanchored)
    {
        TMap<int32,const FPiece*> Roots;
        for (const auto& P : Model)
            if (P.GroundModule()) Roots.Add(P.Id,&P);
        for (const auto& P : Model)
        {
            const auto* Root = Roots.Find(P.FloorId);
            if (!Root || !(*Root)->Floor.Equals(P.Floor)) return false;
        }
    }
    TArray<int32> Linked;
    if (!RebuildContacts(Model,ChangedIds,Linked,bGeometryChanged)) return false;
    Indices.Append(Linked); // 与断裂、脱落的变更在提交前统一去重。
    return ResolveSupports(Model, MoveTemp(Indices), {}, nullptr, Charge);
}
