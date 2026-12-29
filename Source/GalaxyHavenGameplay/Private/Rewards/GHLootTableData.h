#pragma once

#include "Rewards/GHLootTable.h"

struct FGHLootTableRow;
struct FGHLootEntryRow;

namespace GH::Rewards
{
    bool ValidWeights(TConstArrayView<FGHLootTable> Tables, TFunctionRef<double(EGHParam)> ReadWeight);
    // 调用方按批次构造候选目录，和委托、怪物共用编号去重。
    FString BuildTables(TConstArrayView<FGHLootTableRow> Definitions, TConstArrayView<FGHLootEntryRow> Entries,
        TSet<int32>& Seen, TArray<FGHLootTable>& Tables, const UWorld* World);
}
