#pragma once

#include "Building/GHBlueprintTypes.h"

namespace GH::Building::Blueprint
{
    bool NeedsPartition(TConstArrayView<FPiece> Parts, int32 PieceBudget, int32 RootBudget);
    // 确认一笔时只为本区分配连续现场编号。其余条目保留在私人原址，对外不发布。
    EPlacement SelectPartition(FConstructionPlan& Plan, int32 PieceBudget, int32 RootBudget,
        TFunctionRef<bool(const FPiece&)> Accessible);
    uint32 PartitionDigest(const FConstructionPlan& Plan);
}
