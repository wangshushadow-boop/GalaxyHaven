#include "Building/GHBuildingImpact.h"
#include "Building/GHModulePlacement.h"
#include <gametools/destruction/stability.hpp>
#include "Galaxy/GHGalaxyGameState.h"
#include "Planet/GHHomeScene.h"
#include "Planet/GHPlanetCharacter.h"

namespace GH::Building
{
    bool FImpactQueue::Enqueue(const FPiece& Part, int32 Index, FVector Impulse, double SpeedLimit)
    {
        if (Part.Kind != EPart::Module || !Part.Fixed() || !Part.Body.IsValid() || !FMath::IsFinite(SpeedLimit) ||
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
        return Part.Kind == EPart::Module && Part.Fixed() && Part.Id == Hit.Id &&
            Hit.Body.IsValid() && Part.Body == Hit.Body;
    }

    bool PlanDebrisSplit(TArray<FPiece>& Group, int32 TargetId, double Speed, double Threshold,
        TArray<TArray<int32>>& OutGroups)
    {
        namespace D = gametools::destruction;
        if (Group.Num() < 2 || TargetId <= 0 || !FMath::IsFinite(Speed) ||
            !FMath::IsFinite(Threshold) || Threshold <= 0. || Speed < Threshold) return false;
        TMap<int32,int32> ById;
        std::vector<D::StabilityNode> Nodes;
        std::vector<D::StabilityEdge> Edges;
        for (int32 I = 0; I < Group.Num(); ++I)
        {
            const auto& P = Group[I];
            if (P.Id <= 0 || P.Kind != EPart::Module || P.bRemoved || P.GroupId <= 0 ||
                P.GroupId != Group[0].GroupId || ById.Contains(P.Id)) return false;
            ById.Add(P.Id,I);
            Nodes.push_back({uint64(P.Id)});
        }
        if (!ById.Contains(TargetId)) return false;
        TArray<TPair<int32,int32>> Broken;
        for (int32 I = 0; I < Group.Num(); ++I)
        {
            const auto& P = Group[I];
            for (int32 K = 0; K < P.SupportCount(); ++K)
            {
                const auto* J = ById.Find(P.SupportAt(K));
                if (!J || !Module::Supports(Group[*J],P)) continue;
                const int32 Other = Group[*J].Id;
                if (P.Id == TargetId || Other == TargetId) Broken.Emplace(I,Other);
                else Edges.push_back({JointId(P,Group[*J]),uint64(P.Id),uint64(Other),0,0});
            }
        }
        if (Broken.IsEmpty()) return false;
        // 无地锚的同一张结构图，去掉命中件的接头后，剩下的各个连通分量各自成组。
        const auto Plan = D::analyze_stability(Nodes,{},Edges);
        if (Plan.status != D::StabilityStatus::Success || Plan.detached_groups.size() < 2) return false;
        OutGroups.Reset();
        for (const auto& Cut : Broken) Group[Cut.Key].BrokenSupports.AddUnique(Cut.Value);
        for (const auto& Component : Plan.detached_groups)
        {
            auto& Indices = OutGroups.AddDefaulted_GetRef();
            for (const auto Id : Component)
            {
                const int32 I = ById.FindChecked(int32(Id));
                Group[I].GroupId = int32(Component.front());
                Indices.Add(I);
            }
        }
        return true;
    }

    bool PlanImpacts(const TArray<FPiece>& Parts, TConstArrayView<FImpact> Hits, FStructureEdit& Edit)
    {
        FStructureEdit Next;
        for (const auto& Hit : Hits)
        {
            if (!CurrentHit(Parts, Hit)) continue;
            if (Next.Pending.IsEmpty()) Next.Pending = Parts;
            auto& Target = Next.Pending[Hit.Index];
            if (Target.Contacts)
                Target.Contacts = 0;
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
    GH::Building::FStructureEdit Edit;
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
