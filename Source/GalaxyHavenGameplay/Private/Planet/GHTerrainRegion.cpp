#include "Planet/GHPlanetInstance.h"
#include "Algo/BinarySearch.h"
#include "Building/GHBuildingSync.h"
#include "Planet/GHChunkStreaming.h"
#include "Planet/GHHomeGeometry.h"
#include "Planet/GHHomeScene.h"
#include "Planet/GHHomeTrees.h"

namespace GH::Planet
{
    // 等建筑候选也通过校验再发布。只保留实际有差异的格点和已驻留块的网格。
    struct FTerrainUpdate
    {
        double Start = FPlatformTime::Seconds();
        int32 Revision = 0;
        TMap<FIntVector, float> Samples;
        TMap<FIntVector, Inventory::EResource> Fills;
        TArray<FIntVector> Cleared, Dirty;
        TArray<FChunkMesh> Built;
        TArray<int32> Cut, RestoredSlots;
    };
}

uint32 UGHPlanetInstance::LocalCoverage() const
{
    const auto* Sync = GetNetMode() == NM_Client ? GH::Planet::LocalSync(*GetWorld()) : nullptr;
    return Sync ? Sync->Generation() : 0;
}

void UGHPlanetInstance::RecordTrees(TConstArrayView<int32> TreeIds)
{
    using namespace GH::Planet;
    const auto Trees = HomeTerrain->Trees();
    for (const int32 Id : TreeIds)
    {
        const int32 Slot = Algo::BinarySearchBy(Trees, Id, &FTree::Id);
        check(Slot != INDEX_NONE);
        const auto Range = FChunkBox::FromWorld(Frame(), FTrunk(Frame(), Trees[Slot]).Bounds());
        check(Range.IsSet());
        HomeTerrain->RemovedTrees.Add(Id);
        Range->Visit([&](FIntVector Key)
        {
            auto& Chunk = GroundChunks.FindOrAdd(Key);
            Chunk.Revision = TerrainRevision;
            Chunk.RemovedTrees.Add(Id);
        });
    }
}

void UGHPlanetInstance::CollectTerrain(const TSet<FIntVector>& Coverage, const TSet<FIntVector>& Previous, int32 Base,
    TArray<FIntVector>& Replaced, TSet<FIntVector>& Points, TArray<int32>& RemovedTrees) const
{
    Replaced.Reset();
    Points.Reset();
    TSet<int32> Trees;
    for (const auto Key : Coverage)
    {
        const auto* Chunk = GroundChunks.Find(Key);
        if (!Chunk) continue;
        if (Base != INDEX_NONE && Previous.Contains(Key))
        {
            if (Chunk->Revision <= Base) continue;
            // 最后一个样本恢复天然值时，仍要发送这个空块的替换标记。
            Replaced.Add(Key);
        }
        if (const auto* Local = HomeTerrain->EditedChunks.Find(Key)) Points.Append(*Local);
        Trees.Append(Chunk->RemovedTrees);
    }
    Replaced.Sort(GH::Planet::ChunkKeyLess);
    RemovedTrees = Trees.Array();
    RemovedTrees.Sort();
}

TSharedPtr<GH::Planet::FTerrainUpdate> UGHPlanetInstance::PrepareTerrain(
    const TSet<FIntVector>& Coverage, const TSet<FIntVector>& Previous,
    TConstArrayView<FIntVector> Replaced, const TMap<FIntVector, float>& Values,
    const TMap<FIntVector, GH::Inventory::EResource>& Fills, TConstArrayView<int32> RemovedTrees,
    int32 Base, int32 Revision) const
{
    using namespace GH::Planet;
    if (GetOwner()->HasAuthority() || !HomeTerrain || !HomeScene.IsValid() || !HomeScene->IsReady() ||
        Revision < TerrainRevision || (Base != INDEX_NONE && Base != TerrainRevision)) return {};

    auto Updated = Base == INDEX_NONE ? Coverage : Coverage.Difference(Previous);
    for (const auto Key : Replaced)
    {
        if (!Coverage.Contains(Key) || Updated.Contains(Key) || Revision == Base) return {};
        Updated.Add(Key);
    }
    auto Next = MakeShared<FTerrainUpdate>();
    Next->Revision = Revision;
    // 远区施工只推进已确认的世界修订，不遍历本地修改记录。
    if (Updated.IsEmpty() && Coverage.Num() == Previous.Num())
    {
        if (!Values.IsEmpty() || !RemovedTrees.IsEmpty()) return {};
        return Next;
    }
    const auto Retained = [&](FIntVector Key) { return Coverage.Contains(Key) && !Updated.Contains(Key); };
    for (const auto& [Point, Value] : Values)
    {
        bool bExpected = false, bShared = false;
        FChunkSamples::ForPoint(Point, [&](FIntVector Key)
        {
            bExpected |= Updated.Contains(Key);
            bShared |= Retained(Key);
        });
        if (!bExpected) return {};
        const auto* Fill = Fills.Find(Point);
        const auto* Old = HomeTerrain->Changes.Find(Point);
        if (Old && *Old == Value && HomeTerrain->FillAt(Point) == (Fill ? *Fill : GH::Inventory::ResourceCount)) continue;
        // 共享样本改变时，所有依赖它的保留块也应随本批更新。
        if (bShared) return {};
        Next->Samples.Add(Point, Value);
        if (Fill) Next->Fills.Add(Point, *Fill);
    }

    // 释放旧块时，邻块仍在使用的边界和法线样本必须保留。
    TSet<FIntVector> OldPoints;
    for (const auto& [Key, Points] : HomeTerrain->EditedChunks)
        if (Base == INDEX_NONE || (Previous.Contains(Key) && !Retained(Key))) OldPoints.Append(Points);
    const auto Natural = HomeTerrain->GeometrySnapshot(ESurfaceSource::Natural);
    for (const auto Point : OldPoints)
    {
        if (Values.Contains(Point)) continue;
        bool bKeep = false;
        FChunkSamples::ForPoint(Point, [&](FIntVector Key) { bKeep |= Retained(Key); });
        if (bKeep) continue;
        Next->Cleared.Add(Point);
        Next->Samples.Add(Point, float(Natural.Density(Point)));
    }

    // 树干可横跨数块。保留任一关联块就保留同一个移除记录。
    const auto Trees = HomeTerrain->Trees();
    int32 Last = INDEX_NONE;
    for (const int32 Id : RemovedTrees)
    {
        if (Id <= Last) return {};
        Last = Id;
        const int32 Slot = Algo::BinarySearchBy(Trees, Id, &FTree::Id);
        if (Slot == INDEX_NONE) return {};
        const auto Range = FChunkBox::FromWorld(Frame(), FTrunk(Frame(), Trees[Slot]).Bounds());
        bool bExpected = false;
        if (Range) Range->Visit([&](FIntVector Key) { bExpected |= Updated.Contains(Key); });
        if (!bExpected) return {};
        if (!HomeTerrain->TreeRemoved(Id)) Next->Cut.Add(Id);
    }
    for (const int32 Id : HomeTerrain->RemovedTrees)
    {
        if (Algo::BinarySearch(RemovedTrees, Id) != INDEX_NONE) continue;
        const int32 Slot = Algo::BinarySearchBy(Trees, Id, &FTree::Id);
        if (Slot == INDEX_NONE) return {};
        const auto Range = FChunkBox::FromWorld(Frame(), FTrunk(Frame(), Trees[Slot]).Bounds());
        if (!Range) return {};
        bool bKeep = false;
        Range->Visit([&](FIntVector Key) { bKeep |= Retained(Key); });
        if (!bKeep) Next->RestoredSlots.Add(Slot);
    }

    Next->Dirty = FHomeTerrain::AffectedChunks(Next->Samples);
    TArray<FIntVector> Resident;
    for (const auto Key : Next->Dirty)
        if (HomeScene->TerrainInstalled(Key)) Resident.Add(Key);
    if (!Resident.IsEmpty())
    {
        Next->Built = BuildChunks(*HomeTerrain, MoveTemp(Resident), &Next->Samples);
        if (!ChunksComplete(Next->Built)) return {};
    }
    return Next;
}

void UGHPlanetInstance::ApplyTerrain(GH::Planet::FTerrainUpdate& Next)
{
    for (const auto Point : Next.Cleared)
    {
        HomeTerrain->SetSample(Point, {});
        Next.Samples.Remove(Point);
    }
    HomeTerrain->StoreSamples(Next.Samples, Next.Fills);
    HomeTerrain->RemovedTrees.Append(Next.Cut);
    for (const int32 Slot : Next.RestoredSlots)
        HomeTerrain->RemovedTrees.Remove(HomeTerrain->Trees()[Slot].Id);
    TerrainRevision = Next.Revision;

    HomeScene->InvalidateChunks(Next.Dirty);
    if (!Next.Built.IsEmpty() && !HomeScene->InstallChunks(MoveTemp(Next.Built))) return;
    HomeScene->RemoveTrees(Next.Cut);
    if (!Next.RestoredSlots.IsEmpty()) HomeScene->SyncTrees({}, Next.RestoredSlots);
    if (!Next.Dirty.IsEmpty() || !Next.Cut.IsEmpty() || !Next.RestoredSlots.IsEmpty())
    {
        HomeScene->RefreshFloors();
        LogUpdate(TEXT("region"), Next.Start, Next.Dirty.Num(), Next.Samples.Num(), Next.Cut.Num());
    }
}
