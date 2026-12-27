#pragma once

#include "CoreMinimal.h"

#if WITH_DEV_AUTOMATION_TESTS
class AGHWildBeast;
class UNetConnection;
class UWorld;

namespace GH::AI
{
    // 每次只跟踪同一批野兽和两条真实连接，窗口中途换人或断线则本轮无效。
    class FWildCostNet
    {
    public:
        bool IsMeasuring() const { return StartedAt.IsSet(); }
        bool Begin(UWorld& World, TArray<TWeakObjectPtr<AGHWildBeast>> Subjects);
        bool SampleRelevance(UWorld& World);
        bool RecordFlush(UWorld& World);
        bool Report(int32 Steps) const;

    private:
        struct FPeer
        {
            TWeakObjectPtr<UNetConnection> Connection;
            int32 PlayerId = INDEX_NONE;
            uint32 LastBytes = 0;
            uint64 Bytes = 0;
            int32 RelevantMin = MAX_int32;
            int32 RelevantMax = 0;
        };

        bool HasSameConnections(UWorld& World) const;
        TArray<FPeer, TInlineAllocator<2>> Peers;
        TArray<TWeakObjectPtr<AGHWildBeast>> Herd;
        TOptional<uint64> StartedAt;
        uint64 ElapsedCycles = 0;
        int32 Flushes = 0;
        int32 Samples = 0;
    };
}
#endif
