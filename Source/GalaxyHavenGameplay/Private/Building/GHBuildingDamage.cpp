#include "Building/GHBuildingState.h"
#include "Algo/BinarySearch.h"
#include "Building/GHBuildingGrid.h"
#include "Building/GHBuildPreview.h"
#include "Building/GHModuleDamage.h"
#include "Building/GHModuleGround.h"
#include "Building/GHPartShape.h"

using namespace GH::Building;

EPlacement UGHBuildingState::BreakJoint(int32 UpperId, int32 LowerId, int32 JointIndex)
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
    return ResolveSupports(MoveTemp(Edit));
}

EPlacement UGHBuildingState::Blast(FVector Center)
{
    if (!GetOwner()->HasAuthority()) return EPlacement::Invalid;
    FStructureEdit Edit;
    const double Radius = BlastRadius();
    const auto Status = PlanBlast(HomePieces, Center, Radius, Edit, Grid());
    if (Status != EPlacement::Ready) return Status;
    // 爆破移除整件，命中端落在爆破球内并不保证另一端的碰撞已经装好。
    auto* Scene = ActiveScene();
    bool bReady = true;
    for (int32 I : Edit.Changed)
        if (!Module::EnsurePart(Scene,HomePieces[I])) bReady = false;
    if (!bReady) return EPlacement::Pending;
    const int32 Changes = Edit.Changed.Num();
    const auto Result = ResolveSupports(MoveTemp(Edit), {}, &Center);
    if (Result != EPlacement::Ready) return Result;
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
    if (!Module::EnsurePart(ActiveScene(),Part)) return EPlacement::Pending;
    const auto Status = CheckDismantle(*GetWorld(), Part);
    if (Status != EPlacement::Ready)
    {
#if WITH_DEV_AUTOMATION_TESTS
        UE_LOG(LogTemp, Display, TEXT("Drill blocked reason=MillInUse id=%d rev=%d"), Part.Id, BuildRevision);
#endif
        return Status;
    }
    FStructureEdit Edit;
    auto& Next = Edit.Add(Index,Part);
    if (!Next.CutLocal(Part.Pose().InverseTransformPosition(Point), Radius)) return EPlacement::NoChange;
    Next.bRemoved = !Next.BoxCount();
    if (!Next.bRemoved) Next.Contacts = Module::GroundContacts(*GetWorld(), Next);
    return ResolveSupports(MoveTemp(Edit));
}

EPlacement UGHBuildingState::HitModules(int32 Index, FVector Point, int32 Power, double Radius, const FVector* BlastCenter)
{
    if (!GetOwner()->HasAuthority() || !HomePieces.IsValidIndex(Index)) return EPlacement::Stale;
    if (Point.ContainsNaN() || !FMath::IsFinite(Radius) || Radius < 0.) return EPlacement::Invalid;
    TArray<int32, TInlineAllocator<1>> Targets{Index};
    if (BlastCenter)
    {
        // 双方均为小方块时按目标中心判定，其他情况按撞击点。保留主目标优先和现场顺序。
        const auto& Target = HomePieces[Index];
        FBuildingGrid::Visit(Grid(),HomePieces,ShellBounds(Target,Point,Radius),[&](const FPiece& Part)
        {
            if (&Part != &Target && ModuleInShell(Part,Target,Point,Radius))
                Targets.Add(int32(&Part-HomePieces.GetData()));
        });
    }

    FStructureEdit Edit;
    int32 Removed = 0;
    auto* Scene = ActiveScene();
    for (int32 I : Targets)
    {
        const auto& Old = HomePieces[I];
        if (!Module::EnsurePart(Scene,Old)) return EPlacement::Pending;
        FPiece Hit;
        const auto Status = PlanModuleHit(Old, Power, Hit, GetWorld());
        if (Status != EPlacement::Ready) return Status;
        if (Hit.ModuleDamage == Old.ModuleDamage && !Hit.bRemoved) continue;
        Removed += int32(Hit.bRemoved);
        Edit.Changed.Add(I);
        Edit.Pending.Add(MoveTemp(Hit));
    }
    if (!Edit.Changed.IsEmpty())
    {
        const auto Result = Removed ? ResolveSupports(MoveTemp(Edit), {}, BlastCenter) :
            CommitConstruction({.Updated = Edit.Pending}, [] { return true; });
        if (Result != EPlacement::Ready) return Result;
    }
    if (BlastCenter)
        UE_LOG(LogTemp, Display, TEXT("GalaxyHaven shell target=%d radius=%.2f damage=%d hits=%d removed=%d rev=%d"),
            HomePieces[Index].Id, Radius, Power, Targets.Num(), Removed, BuildRevision);
    return EPlacement::Ready;
}
