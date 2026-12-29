#pragma once

#include "Planet/GHChunkStreaming.h"
#include "Planet/GHSurfaceMesh.h"
#include "Async/Future.h"

namespace GH::Planet
{
    // 每个键至多处于一种状态：在途、已算好等待安装、已安装（含无表面）。
    struct FChunkSlot
    {
        uint64 Request = 0;
        TUniquePtr<FChunkMesh> Pending;
        bool bInstalled = false;
        bool bHasSurface = false;
        bool bKeep = false; // 仅在 UpdateOrder 内标记本轮仍需保留的槽。
        uint32 Natural = 0;
        uint32 Surface = 0;
    };

    // 按需求优先级调度任务和管理构网结果。观察者、碰撞组件及安装由场景管理。
    class FChunkQueue
    {
    public:
        TArray<FChunkRequest> Order;
        TArray<FChunkKey> Retire;
        void UpdateOrder(TArray<FChunkRequest> Next);
        void Dispatch(const FHomeTerrain& Field);
        bool Receive();
        bool IsIdle() const { return bIdle && Retire.IsEmpty(); }
        void Invalidate(TConstArrayView<FChunkKey> Dirty);
        void RecordInstalled(const FChunkMesh& Chunk);
        void Release(FChunkKey Key) { Slots.Remove(Key); }
        const FChunkSlot* Find(FChunkKey Key) const { return Slots.Find(Key); }
        TUniquePtr<FChunkMesh> Take(FChunkKey Key);
        TSet<FChunkKey> InstalledKeys() const;
        bool Digest(TConstArrayView<FChunkKey> Keys, bool bNatural, uint32& OutCRC) const;

    private:
        static constexpr int32 BatchSize = 16;
        static constexpr int32 Window = BatchSize * 4;
        TMap<FChunkKey, FChunkSlot> Slots;
        TSharedPtr<const FHomeTerrain> Snapshot;
        TFuture<TArray<FChunkMesh>> Work;
        uint64 Serial = 0;
        bool bIdle = false;
    };
}
