#pragma once

#include "Building/GHBlockGrid.h"
#include <span>

namespace GH::Building::Block
{
    // 仅传入本次裁决可修改的临时网格。对外的 PlanShell 仍接收并校验稀疏片段。
    bool PlanDenseShell(std::span<uint32> Materials, TConstArrayView<uint8> Hits,
        int32 Power, TMap<int32,int32>& Scars, TArray<FChange>& Changes, TArray<TArray<uint8>>& Components,
        const UWorld* World = nullptr);
}
