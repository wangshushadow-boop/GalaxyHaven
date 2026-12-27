#pragma once

#include "CoreMinimal.h"
#include "Journey/GHJourneyState.h"

// 只有专服保留抽取记录。队首的材料和数量在入包前不受目录更新影响。
struct GALAXYHAVENGAMEPLAY_API FGHRewardQueue
{
    struct FDrop { uint64 DrawId; int32 TableId; int32 TableVersion; int32 Material; int32 Amount; };

    bool CanGrant(bool bWild, int32 Encounter, const FGHLootSummary& Summary) const;
    void Grant(bool bWild, int32 Encounter, FDrop Drop, FGHLootSummary& Summary);
    bool CanCollect(const FGHLootSummary& Summary) const;
    void Collect(FGHLootSummary& Summary);

private:
    friend class FGHQuestRewardsTest;
    int32 LastDefeat = 0;
    int32 LastWildDefeat = 0;
    TArray<FDrop> Drops;
    void Refresh(FGHLootSummary& Summary) const;
};
