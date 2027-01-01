#include "Building/GHBuildingImpact.h"
#include "Algo/BinarySearch.h"
#include "Debug/GHDebug.h"
#include "Building/GHModulePlacement.h"
#include "Building/GHSupportIndex.h"
#include <gametools/destruction/support.hpp>
#include "Galaxy/GHGalaxyGameState.h"
#include "Planet/GHHomeScene.h"
#include "Planet/GHPlanetCharacter.h"

namespace GH::Building
{
    bool FImpactQueue::Enqueue(const FPiece& Part, int32 Index, FVector Impulse, double SpeedLimit)
    {
        if (Part.Kind != EPart::Module || !Part.Active() || !FMath::IsFinite(SpeedLimit) ||
            SpeedLimit <= 0 || !FMath::IsFinite(Impulse.SizeSquared()) ||
            Impulse.Size() < Part.MassKg() * SpeedLimit) return false;
        Retain({Index, Part.Id, Part.Body, Impulse});
        return true;
    }

    void FImpactQueue::Retain(const FImpact& Hit)
    {
        if (auto* Old = Targets.Find(Hit.Id))
        {
            if (Old->Body == Hit.Body && Old->Impulse.SizeSquared() >= Hit.Impulse.SizeSquared()) return;
        }
        else Order.Enqueue(Hit.Id);
        Targets.Add(Hit.Id, Hit);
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
        if (Group.Num() < 2 || TargetId <= 0 || !FMath::IsFinite(Speed) ||
            !FMath::IsFinite(Threshold) || Threshold <= 0. || Speed < Threshold) return false;
        return RegroupDebris(Group,OutGroups,TargetId);
    }

    bool RegroupDebris(TArray<FPiece>& Group, TArray<TArray<int32>>& OutGroups, int32 IsolateId)
    {
        namespace D = gametools::destruction;
        int32 SourceId = 0;
        TMap<int32,int32> ById;
        std::vector<D::NodeId> Nodes;
        std::vector<D::Connection> Edges;
        for (int32 I = 0; I < Group.Num(); ++I)
        {
            const auto& P = Group[I];
            if (!IsolateId && P.bRemoved) continue;
            if (!SourceId) SourceId = P.GroupId;
            if (P.Id <= 0 || P.Kind != EPart::Module || P.bRemoved || P.GroupId <= 0 ||
                P.GroupId != SourceId || ById.Contains(P.Id)) return false;
            ById.Add(P.Id,I);
            Nodes.push_back(uint64(P.Id));
        }
        for (const auto& P : Group)
        {
            if (P.bRemoved) continue;
            for (int32 K = 0; K < P.SupportCount(); ++K)
            {
                const auto* J = ById.Find(P.SupportAt(K));
                if (!J || !Module::Supports(Group[*J],P)) continue;
                Edges.push_back({JointId(P,Group[*J]), uint64(P.Id), uint64(Group[*J].Id)});
            }
        }
        D::SupportResult Plan;
        if (IsolateId)
        {
            auto Split = D::isolate_node(Nodes,Edges,uint64(IsolateId));
            if (Split.status != D::SupportStatus::Success || Split.cuts.empty()) return false;
            for (const auto Joint : Split.cuts)
                Group[ById.FindChecked(JointUpperId(Joint))].BrokenSupports.AddUnique(JointLowerId(Joint));
            Plan = {Split.status,MoveTemp(Split.groups)};
        }
        else Plan = D::analyze_support(Nodes,{},Edges);
        if (Plan.status != D::SupportStatus::Success) return false;
        OutGroups.Reset();
        for (const auto& Component : Plan.detached_groups)
        {
            // 钻空的成员可能在本次断裂中独立成组。保留原编号，不能生成无碰撞的刚体。
            auto& Root = Group[ById.FindChecked(int32(Component.front()))];
            if (Component.size() == 1 && !Root.BoxCount())
            {
                Root.GroupId = 0;
                Root.bRemoved = true;
                continue;
            }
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
        FStockModel Model{Parts,Next,{}};
        for (const auto& Hit : Hits)
        {
            if (!CurrentHit(Parts, Hit)) continue;
            // 同一目标再次受击沿用本批已撤下的地锚和已断接头，世界槽位始终不变。
            const auto& Target = Model[Hit.Index];
            if (Target.Contacts)
            {
                Model.Write(Hit.Index).Contacts = 0;
                continue;
            }
            // 仅显式支点能传力。按现场的编号顺序写入断边，避免反复遍历整张构件表。
            TArray<int32,TInlineAllocator<4>> Broken;
            for (int32 I = 0; I < Target.SupportCount(); ++I)
            {
                const int32 J = Algo::BinarySearchBy(Parts,Target.SupportAt(I),&FPiece::Id);
                if (J != INDEX_NONE && Parts[J].Supports(Target)) Broken.Add(Parts[J].Id);
            }
            if (Broken.IsEmpty()) continue;
            Broken.Sort();
            Model.Write(Hit.Index).BrokenSupports.Append(Broken);
        }
        if (Next.Changed.IsEmpty()) return false;
        Edit = MoveTemp(Next);
        return true;
    }
}

void AGHHomeScene::StepStructures(float DeltaSeconds)
{
    if (!State.IsValid() || !State->HasAuthority()) return;
    // 按目标限额，不按碰撞盒计数。剩余目标保留原顺序，下一步再用最新结构复核。
    auto& Structures = State->Planet().Structures();
    Structures.AdvanceBurns();
    TArray<GH::Building::FImpact> Batch;
    const int32 Budget = FMath::Max(1, int32(GH::Debug::Read(GetWorld(), EGHParam::ImpactTargetsPerStep)));
    Impacts.Take(Budget, Batch);
    // 已换盒的旧撞击不占用本步绞盘的断边预算。
    Batch.RemoveAll([&](const auto& Hit) { return !GH::Building::CurrentHit(Structures.Pieces(), Hit); });
    bStepStructures = Impacts.Num() != 0;
    for (const auto& Walker : LandedPlayers)
        if (auto* Player = Walker.Get(); Player && Player->WinchTool())
            bStepStructures |= Player->WinchTool()->Step(*State.Get(), DeltaSeconds, Budget, Batch);
    if (Batch.IsEmpty()) return;
    if (const int32 Targets = Structures.ApplyImpacts(Batch))
        UE_LOG(LogTemp, Display, TEXT("GalaxyHaven impact step targets=%d pending=%d rev=%d"),
            Targets, Impacts.Num(), Structures.Revision());
}

int32 UGHBuildingState::ApplyImpacts(TArray<GH::Building::FImpact>& Batch)
{
    GH::Building::FStructureEdit Edit;
    if (!GH::Building::PlanImpacts(HomePieces, Batch, Edit)) return 0;
    // 结构连带脱落不能让已换盒的目标再次收到旧冲量。
    Batch.RemoveAll([&](const auto& Hit) { return !Edit.Changed.Contains(Hit.Index); });
    const int32 Targets = Edit.Changed.Num();
    return ResolveSupports(MoveTemp(Edit), Batch) == GH::Building::EPlacement::Ready ? Targets : 0;
}
