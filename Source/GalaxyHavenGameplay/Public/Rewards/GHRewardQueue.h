#pragma once

#include "CoreMinimal.h"
#include "Shared/GHResult.h"
#include "Rewards/GHLootSummary.h"

enum class EGHMonsterSite : uint8;
struct FGHInventorySnapshot;
class UGHPlayerSession;

namespace GH::Rewards
{
    // 家园物资和市场退货按背包余量领取，战利品整笔领取。库存提交成功后只扣除实领数量。
    GALAXYHAVENGAMEPLAY_API EGHResult PlanLoot(const FGHLootSummary& Summary, FGHInventorySnapshot& Bag, int32& Taken);
}

// 只有专服保留抽取记录。队首的材料和数量在入包前不受目录更新影响。
struct GALAXYHAVENGAMEPLAY_API FGHRewardQueue
{
    // 只保存击败时已获得的资格。表号为零表示仅助攻，已接数为零表示只获掉落。
    struct FDefeat
    {
        EGHMonsterSite Site;
        int32 MonsterId;
        int32 Encounter;
        int32 Serial;
        int32 PlayerId;
        int32 Accepted;
        int32 TableId;
        uint64 Seed;
        TOptional<FGHRewardDrop> Drawn;
    };

    DECLARE_DELEGATE_OneParam(FResume, UGHPlayerSession&);
    static FResume Resume;
    const FDefeat* Next(EGHMonsterSite Site) const;
    bool CanQueue(const FDefeat& Event) const;
    bool HasDeferred() const { return !Camp.IsEmpty() || !Field.IsEmpty(); }
    bool CanGrant(EGHMonsterSite Site, int32 Serial, bool bDrop, const FGHLootSummary& Summary) const;
    void Grant(EGHMonsterSite Site, int32 Serial, const TOptional<FGHRewardDrop>& Drop, FGHLootSummary& Summary);
    bool CanCollect(const FGHLootSummary& Summary) const;
    void Collect(FGHLootSummary& Summary, int32 Taken);
    void Refresh(FGHLootSummary& Summary) const;
    // 击败流水号和未决凭证属于来源世界，已发放但未领取的掉落仍随玩家走。
    void SwapReceipts(FGHRewardQueue& Other)
    {
        Swap(Camp, Other.Camp);
        Swap(Field, Other.Field);
        Swap(LastCampDefeat, Other.LastCampDefeat);
        Swap(LastFieldDefeat, Other.LastFieldDefeat);
    }

private:
    friend class UGHPlayerSession;
    friend class FGHQuestRewardsTest;
    friend struct FGHPlayerSlot;
    TArray<FDefeat> Camp;
    TArray<FDefeat> Field;
    int32 LastCampDefeat = 0;
    int32 LastFieldDefeat = 0;
    int32 HeadIndex = 0;
    TArray<FGHRewardDrop> Drops;
};
