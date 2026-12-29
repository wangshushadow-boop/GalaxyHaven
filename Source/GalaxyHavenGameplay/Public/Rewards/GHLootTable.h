#pragma once

#include "CoreMinimal.h"
#include "Debug/GHParamId.h"

struct FGHLootEntry
{
    int32 Material = INDEX_NONE;
    int32 Amount = 0;
    EGHParam WeightKey = EGHParam::Count;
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
