#pragma once

#include "CoreMinimal.h"
#include "Debug/GHParamId.h"

struct FGHLootEntry
{
    int32 Material = INDEX_NONE;
    int32 Amount = 0;
    EGHParam WeightKey = EGHParam::Invalid;
};

struct GALAXYHAVENGAMEPLAY_API FGHLootTable
{
    int32 Id = 0;
    int32 Version = 0;
    TArray<FGHLootEntry> Entries;
    TArray<uint32> Weights;
    void CaptureValues(const UWorld* World);
    uint32 TotalWeight() const;
    const FGHLootEntry* Draw(uint32 Ticket) const;
};

// 只有专服持有抽样表。玩家收到的掉落沿用抽中时的单表版本。
struct GALAXYHAVENGAMEPLAY_API FGHLootCatalog
{
    int32 Version = 0;
    TArray<FGHLootTable> Tables;
    const FGHLootTable* Find(int32 Id) const;
    bool AllowsWeights(TConstArrayView<double> Values) const;
    bool CaptureValues(const UWorld* World);
};

namespace GH::Rewards
{
    GALAXYHAVENGAMEPLAY_API FString LoadCatalog(FGHLootCatalog& Out, const UWorld* World);
}
