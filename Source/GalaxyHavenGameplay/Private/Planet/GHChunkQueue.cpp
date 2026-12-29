#include "Planet/GHChunkQueue.h"
#include "Planet/GHHomeGeometry.h"
#include "Async/Async.h"
#include "Misc/Crc.h"
#include <utility>

namespace GH::Planet
{
    void FChunkQueue::UpdateOrder(TArray<FChunkRequest> Next)
    {
        Order = MoveTemp(Next);
        bIdle = false;
        // 已安装块可保留到缓存圈。未安装的结果只保留当前队首，转向后同步淘汰旧预取。
        int32 Remaining = Window;
        for (const auto& Request : Order)
        {
            auto* Slot = Slots.Find(Request.Key);
            const bool bInstalled = Slot && Slot->bInstalled;
            if (!Request.Priority.retain(bInstalled, Remaining)) continue;
            if (!bInstalled) --Remaining;
            if (Slot) Slot->bKeep = true;
        }
        Retire.Reset();
        for (auto It = Slots.CreateIterator(); It; ++It)
        {
            if (std::exchange(It.Value().bKeep, false)) continue;
            if (It.Value().bInstalled) Retire.Add(It.Key());
            else It.RemoveCurrent();
        }
        Retire.Sort(ChunkKeyLess);
    }

    // 一个有界批次。后台只持有不可变输入，关场后没有回调能访问场景。
    void FChunkQueue::Dispatch(const FHomeTerrain& Field)
    {
        if (Work.IsValid()) return;
        int32 Remaining = Window;
        bool bWaitingForInstall = false;
        TArray<FChunkKey> Keys;
        for (const auto& Request : Order)
        {
            // 新块已超出窗口时停止，避免先为它创建空槽。
            if (!Request.Priority.retain(false, Remaining)) break;
            auto& Slot = Slots.FindOrAdd(Request.Key);
            if (Slot.bInstalled) continue;
            --Remaining;
            bWaitingForInstall |= Request.Priority.requires_installation();
            if (Slot.Pending || Slot.Request) continue;
            Slot.Request = Serial + 1;
            Keys.Add(Request.Key);
            if (Keys.Num() == BatchSize) break;
        }
        if (Keys.IsEmpty())
        {
            bIdle = !bWaitingForInstall;
            return;
        }
        ++Serial;
        if (!Snapshot) Snapshot = MakeShared<FHomeTerrain>(Field.GeometrySnapshot(ESurfaceSource::Geometry));
        Work = Async(EAsyncExecution::ThreadPool, [Source = Snapshot, BatchKeys = MoveTemp(Keys)]() mutable
        {
            auto Built = BuildChunks(*Source, MoveTemp(BatchKeys));
            // 只有本批已施工的块需要另算天然摘要。空服重开也能校验同一份天然输入。
            const auto Initial = Source->GeometrySnapshot(ESurfaceSource::Natural);
            for (auto& Chunk : Built)
            {
                Chunk.NaturalHash = Chunk.SurfaceHash;
                if (!Source->IsEdited(Chunk.Key)) continue;
                const auto Natural = BuildChunk(Initial, Chunk.Key);
                if (Natural.Result == EChunkResult::Failed) Chunk.Result = EChunkResult::Failed;
                Chunk.NaturalHash = Natural.SurfaceHash;
            }
            return Built;
        });
    }

    bool FChunkQueue::Receive()
    {
        if (!Work.IsValid() || !Work.IsReady()) return true;
        auto Built = Work.Consume();
        for (auto& Chunk : Built)
        {
            auto* Slot = Slots.Find(Chunk.Key);
            if (!Slot || Slot->Request != Serial) continue;
            if (Chunk.Result == EChunkResult::Failed) return false;
            Slot->Request = 0;
            Slot->Pending = MakeUnique<FChunkMesh>(MoveTemp(Chunk));
        }
        return true;
    }

    bool FChunkQueue::Digest(TConstArrayView<FChunkKey> Keys, bool bNatural, uint32& OutCRC) const
    {
        uint32 CRC = 0;
        for (const auto& Key : Keys)
        {
            const auto* Slot = Slots.Find(Key);
            if (!Slot || !Slot->bInstalled) return false;
            // 每块的摘要已包含键、空块标记和按毫米量化的几何。
            const uint32 Hash = bNatural ? Slot->Natural : Slot->Surface;
            CRC = FCrc::MemCrc32(&Hash, sizeof(Hash), CRC);
        }
        OutCRC = CRC;
        return true;
    }

    void FChunkQueue::Invalidate(TConstArrayView<FChunkKey> Dirty)
    {
        Snapshot.Reset();
        bIdle = false;
        for (const auto& Key : Dirty)
        {
            auto* Slot = Slots.Find(Key);
            if (Slot && !Slot->bInstalled) Slots.Remove(Key);
        }
    }

    void FChunkQueue::RecordInstalled(const FChunkMesh& Chunk)
    {
        auto& Slot = Slots.FindChecked(Chunk.Key);
        if (!Slot.bInstalled) Slot.Natural = Chunk.NaturalHash;
        Slot.Surface = Chunk.SurfaceHash;
        Slot.bHasSurface = Chunk.Result == EChunkResult::Surface;
        Slot.bInstalled = true;
    }

    TUniquePtr<FChunkMesh> FChunkQueue::Take(FChunkKey Key)
    {
        auto* Slot = Slots.Find(Key);
        if (!Slot) return {};
        return MoveTemp(Slot->Pending);
    }

    TSet<FChunkKey> FChunkQueue::InstalledKeys() const
    {
        TSet<FChunkKey> Result;
        for (const auto& Pair : Slots)
            if (Pair.Value.bInstalled) Result.Add(Pair.Key);
        return Result;
    }
}
