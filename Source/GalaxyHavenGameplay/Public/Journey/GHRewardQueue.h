#pragma once

#include "CoreMinimal.h"
#include "Journey/GHJourneyState.h"

enum class EGHMonsterSite : uint8;

// 只有专服保留抽取记录。队首的材料和数量在入包前不受目录更新影响。
struct GALAXYHAVENGAMEPLAY_API FGHRewardQueue
{
    struct FDrop { uint64 DrawId; int32 TableId; int32 TableVersion; int32 Material; int32 Amount; };

    bool CanGrant(EGHMonsterSite Site, int32 Serial, bool bDrop, const FGHLootSummary& Summary) const;
    void Grant(EGHMonsterSite Site, int32 Serial, const TOptional<FDrop>& Drop, FGHLootSummary& Summary);
    bool CanCollect(const FGHLootSummary& Summary) const;
    void Collect(FGHLootSummary& Summary);

private:
    friend class FGHQuestRewardsTest;
    int32 LastCampDefeat = 0;
    int32 LastFieldDefeat = 0;
    TArray<FDrop> Drops;
    void Refresh(FGHLootSummary& Summary) const;
};
