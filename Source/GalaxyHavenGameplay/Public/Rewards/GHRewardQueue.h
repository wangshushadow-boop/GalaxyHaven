#pragma once

#include "CoreMinimal.h"
#include "Shared/GHResult.h"
#include "Rewards/GHLootSummary.h"

enum class EGHMonsterSite : uint8;
struct FGHInventorySnapshot;
class UGHPlayerSession;

namespace GH::Rewards
{
    // 入包试算只使用已抽中的队首快照。专服提交库存成功后才可从队列移除。
    GALAXYHAVENGAMEPLAY_API EGHResult PlanLoot(const FGHLootSummary& Summary, FGHInventorySnapshot& Bag);
}

// 只有专服保留抽取记录。队首的材料和数量在入包前不受目录更新影响。
struct GALAXYHAVENGAMEPLAY_API FGHRewardQueue
{
    struct FDrop { uint64 DrawId; int32 TableId; int32 TableVersion; int32 Material; int32 Amount; };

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
        TOptional<FDrop> Drawn;
    };

    DECLARE_DELEGATE_OneParam(FResume, UGHPlayerSession&);
    static FResume Resume;
    const FDefeat* Next(EGHMonsterSite Site) const;
    bool CanQueue(const FDefeat& Event) const;
    bool HasDeferred() const { return !Camp.IsEmpty() || !Field.IsEmpty(); }
    bool CanGrant(EGHMonsterSite Site, int32 Serial, bool bDrop, const FGHLootSummary& Summary) const;
    void Grant(EGHMonsterSite Site, int32 Serial, const TOptional<FDrop>& Drop, FGHLootSummary& Summary);
    bool CanCollect(const FGHLootSummary& Summary) const;
    void Collect(FGHLootSummary& Summary);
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
    TArray<FDefeat> Camp;
    TArray<FDefeat> Field;
    int32 LastCampDefeat = 0;
    int32 LastFieldDefeat = 0;
    int32 HeadIndex = 0;
    TArray<FDrop> Drops;
};
