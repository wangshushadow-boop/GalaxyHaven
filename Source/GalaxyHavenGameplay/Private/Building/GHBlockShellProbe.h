#pragma once

#if WITH_DEV_AUTOMATION_TESTS
#include "Building/GHBlockTypes.h"
#include "Building/GHHomeBuilding.h"

namespace GH::Building::Block::ShellTest
{
    // 单独采样转换缓冲区的最终容量。不同阶段的容器可能不同时存活，不代表内存峰值。
    struct FBuffers
    {
        SIZE_T Selection = 0, Owner = 0, Materials = 0, Sparse = 0, Decoded = 0;
    };
    inline thread_local FBuffers* Capture = nullptr;

    struct FResult
    {
        TArray<uint8> Hits;
        TMap<int64,int32> Scars;
        TArray<FChange> Changes;
        FWallEdit Edit;
        TArray<int32> LocalToWorld;
    };

    // 首件为已经命中的地基。只计划本次炮击，不接触世界、物理或复制通道。
    bool PlanShot(const TArray<FPiece>& Parts, FIntVector Origin, double Radius, int32 Power,
        const TMap<int64,int32>& Previous, FResult& Out);
}
#endif
