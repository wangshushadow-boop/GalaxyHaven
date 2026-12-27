#include "Building/GHBuildingState.h"
#include "Building/GHBuildBaseline.h"
#include "Building/GHBuildPreview.h"
#include "Building/GHModuleDamage.h"
#include "Building/GHModuleGround.h"

using namespace GH::Building;

bool UGHBuildingState::BreakJoint(int32 UpperId, int32 LowerId, int32 JointIndex)
{
    if (!GetOwner()->HasAuthority() || UpperId <= 0 || LowerId <= 0 || UpperId == LowerId) return false;
    const int32 Index = HomePieces.IndexOfByPredicate([&](const FPiece& P) { return P.Fixed() && P.Id == UpperId; });
    if (Index == INDEX_NONE) return false;
    TArray<FGHBrokenFace> Cut;
    int32 Selected = 0;
    if (SelectJoint(HomePieces, HomePieces[Index], JointIndex, Selected, nullptr, &Cut) != EPlacement::Ready ||
        Selected != LowerId || Cut.Num() > FGHBrokenFace::MaxFaces - HomePieces[Index].BrokenFaces.Num())
        return false;
#if WITH_DEV_AUTOMATION_TESTS
    Baseline::FStage CopyTime(&Baseline::FSample::Copy);
#endif
    auto Pending = HomePieces;
#if WITH_DEV_AUTOMATION_TESTS
    CopyTime.Stop(Pending.Num());
#endif
    if (Cut.IsEmpty()) Pending[Index].BrokenSupports.Add(LowerId);
    else Pending[Index].BrokenFaces.Append(Cut);
    return ResolveSupports(Pending, {Index});
}

EPlacement UGHBuildingState::Blast(FVector Center)
{
    if (!GetOwner()->HasAuthority()) return EPlacement::Invalid;
    FStructureEdit Edit;
    const double Radius = BlastRadius();
    const auto Status = PlanBlast(HomePieces, Center, Radius, Edit);
    if (Status != EPlacement::Ready) return Status;
    const int32 Changes = Edit.Changed.Num();
    if (!ResolveSupports(Edit.Pending, MoveTemp(Edit.Changed), {}, &Center)) return EPlacement::Stale;
    UE_LOG(LogTemp, Display, TEXT("GalaxyHaven blast center=%s radius=%.1f changes=%d rev=%d"),
        *Center.ToString(), Radius, Changes, BuildRevision);
    return EPlacement::Ready;
}

EPlacement UGHBuildingState::Drill(const UGHBuildingBox& Box, int32 TargetId, FVector Point, double Radius)
{
    const int32 Index = Box.PieceIndex;
    if (!GetOwner()->HasAuthority() || !HomePieces.IsValidIndex(Index)) return EPlacement::Stale;
    const auto& Part = HomePieces[Index];
    if (!Part.Fixed() || Part.Id != TargetId || !Part.Owns(&Box)) return EPlacement::Stale;
    const auto Status = CheckDismantle(*GetWorld(), Part);
    if (Status != EPlacement::Ready)
    {
#if WITH_DEV_AUTOMATION_TESTS
        UE_LOG(LogTemp, Display, TEXT("Drill blocked reason=MillInUse id=%d rev=%d"), Part.Id, BuildRevision);
#endif
        return Status;
    }
#if WITH_DEV_AUTOMATION_TESTS
    Baseline::FStage CopyTime(&Baseline::FSample::Copy);
#endif
    auto Pending = HomePieces;
#if WITH_DEV_AUTOMATION_TESTS
    CopyTime.Stop(Pending.Num());
#endif
    auto& Next = Pending[Index];
    if (!Next.CutLocal(Part.Pose().InverseTransformPosition(Point), Radius)) return EPlacement::NoChange;
    Next.bRemoved = Next.Drill.Remaining <= 0;
    if (!Next.bRemoved) Next.Contacts = Module::GroundContacts(*GetWorld(), Next);
    return ResolveSupports(Pending, {Index}) ? EPlacement::Ready : EPlacement::Stale;
}

EPlacement UGHBuildingState::HitModules(int32 Index, FVector Point, int32 Power, double Radius, const FVector* BlastCenter)
{
    if (!GetOwner()->HasAuthority() || !HomePieces.IsValidIndex(Index)) return EPlacement::Stale;
    TArray<int32, TInlineAllocator<1>> Targets{Index};
    if (BlastCenter)
        for (int32 I = 0; I < HomePieces.Num(); ++I)
            if (I != Index && ModuleInShell(HomePieces[I], HomePieces[Index], Point, Radius))
                Targets.Add(I);

    TArray<FPiece> Hits;
    TArray<int32> Changed;
    int32 Removed = 0;
    for (int32 I : Targets)
    {
        const auto& Old = HomePieces[I];
        FPiece Hit;
        const auto Status = PlanModuleHit(Old, Power, Hit, GetWorld());
        if (Status != EPlacement::Ready) return Status;
        if (Hit.ModuleDamage == Old.ModuleDamage && !Hit.bRemoved) continue;
        Removed += int32(Hit.bRemoved);
        Changed.Add(I);
        Hits.Add(MoveTemp(Hit));
    }
    if (Removed)
    {
#if WITH_DEV_AUTOMATION_TESTS
        Baseline::FStage CopyTime(&Baseline::FSample::Copy);
#endif
        auto Pending = HomePieces;
#if WITH_DEV_AUTOMATION_TESTS
        CopyTime.Stop(Pending.Num());
#endif
        for (int32 I = 0; I < Changed.Num(); ++I) Pending[Changed[I]] = MoveTemp(Hits[I]);
        if (!ResolveSupports(Pending, MoveTemp(Changed), {}, BlastCenter)) return EPlacement::Stale;
    }
    else if (!Changed.IsEmpty() && !CommitConstruction({.Updated = Hits}, [] { return true; })) return EPlacement::Stale;
    if (BlastCenter)
        UE_LOG(LogTemp, Display, TEXT("GalaxyHaven shell target=%d radius=%.2f damage=%d hits=%d removed=%d rev=%d"),
            HomePieces[Index].Id, Radius, Power, Targets.Num(), Removed, BuildRevision);
    return EPlacement::Ready;
}
