#include "Building/GHBuildingImpact.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Planet/GHHomeScene.h"
#include "Planet/GHPlanetCharacter.h"

namespace GH::Building
{
    bool FImpactQueue::Enqueue(const FPiece& Part, int32 Index, FVector Impulse, double SpeedLimit)
    {
        if (!Part.Fixed() || !Part.Body.IsValid() || !FMath::IsFinite(SpeedLimit) ||
            SpeedLimit <= 0 || !FMath::IsFinite(Impulse.SizeSquared()) ||
            Impulse.Size() < Part.MassKg() * SpeedLimit) return false;
        if (auto* Old = Targets.Find(Part.Id))
        {
            if (Old->Body == Part.Body && Old->Impulse.SizeSquared() >= Impulse.SizeSquared()) return true;
        }
        else Order.Enqueue(Part.Id);
        Targets.Add(Part.Id, FImpact{Index, Part.Id, Part.Body, Impulse});
        return true;
    }

    void FImpactQueue::Take(int32 Budget, TArray<FImpact>& Out)
    {
        Out.Reset();
        int32 Id;
        while (Out.Num() < Budget && Order.Dequeue(Id))
            Out.Add(Targets.FindAndRemoveChecked(Id));
    }

    static bool CurrentHit(const TArray<FPiece>& Parts, const FImpact& Hit)
    {
        if (!Parts.IsValidIndex(Hit.Index)) return false;
        const auto& Part = Parts[Hit.Index];
        return Part.Fixed() && Part.Id == Hit.Id && Hit.Body.IsValid() && Part.Body == Hit.Body;
    }

    bool PlanImpacts(const TArray<FPiece>& Parts, TConstArrayView<FImpact> Hits, FWallEdit& Edit)
    {
        FWallEdit Next;
        for (const auto& Hit : Hits)
        {
            if (!CurrentHit(Parts, Hit)) continue;
            if (Next.Pending.IsEmpty()) Next.Pending = Parts;
            auto& Target = Next.Pending[Hit.Index];
            if (IsRoot(Target.Kind) || Target.GroundModule())
            {
                if (!Target.Contacts) continue;
                Target.Contacts = 0;
            }
            else
            {
                const int32 Before = Target.BrokenSupports.Num();
                for (const auto& Lower : Parts)
                    if (Lower.Fixed() && Lower.Supports(Target)) Target.BrokenSupports.Add(Lower.Id);
                if (Target.BrokenSupports.Num() == Before) continue;
            }
            Next.Changed.Add(Hit.Index);
        }
        if (Next.Changed.IsEmpty()) return false;
        Edit = MoveTemp(Next);
        return true;
    }
}

AGHHomeScene::AGHHomeScene()
{
    PrimaryActorTick.bCanEverTick = true;
    PrimaryActorTick.bStartWithTickEnabled = false;
    PrimaryActorTick.TickGroup = TG_PrePhysics;
}

void AGHHomeScene::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    if (!State.IsValid() || !State->HasAuthority() || !IsReady()) return;
    // 按目标限额，不按碰撞盒计数。剩余目标保留原顺序，下一步再用最新结构复核。
    TArray<GH::Building::FImpact> Batch;
    const int32 Budget = FMath::Max(1, State->ImpactTargetsPerStep);
    Impacts.Take(Budget, Batch);
    // 已换盒的旧撞击不占用本步绞盘的断边预算。
    Batch.RemoveAll([&](const auto& Hit) { return !GH::Building::CurrentHit(State->HomePieces, Hit); });
    bool bTethered = false;
    for (const auto& Pair : PreviousPawns)
        if (auto* Player = Pair.Key.Get()) bTethered |= Player->StepWinch(*State.Get(), DeltaSeconds, Budget, Batch);
    if (!Impacts.Num() && !bTethered) SetActorTickEnabled(false);
    if (Batch.IsEmpty()) return;
    GH::Building::FWallEdit Edit;
    if (!GH::Building::PlanImpacts(State->HomePieces, Batch, Edit)) return;
    // 结构连带脱落不能让已换盒的目标再次收到旧冲量。
    Batch.RemoveAll([&](const auto& Hit) { return !Edit.Changed.Contains(Hit.Index); });
    const int32 Targets = Edit.Changed.Num();
    if (State->ResolveSupports(Edit.Pending, MoveTemp(Edit.Changed), Batch))
    {
        UE_LOG(LogTemp, Display, TEXT("GalaxyHaven impact step targets=%d pending=%d rev=%d"),
            Targets, Impacts.Num(), State->GetBuildRevision());
    }
}
