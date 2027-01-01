#pragma once

#include "CoreMinimal.h"
#include "Shared/GHResult.h"
#include "Rewards/GHLootSummary.h"
#include "Combat/GHMonsterDefinition.h"
#include "GHRewardQueue.generated.h"

struct FGHInventorySnapshot;
class UGHPlayerSession;

namespace GH::Rewards
{
    constexpr uint64 MakeDrawId(int32 Encounter, int32 PlayerId)
    {
        return (uint64(uint32(Encounter)) << 32) | uint32(PlayerId);
    }

    // 家园回收物资按背包余量领取，战利品整笔领取。库存提交成功后只扣除实领数量。
    GALAXYHAVENGAMEPLAY_API EGHResult PlanLoot(const FGHLootSummary& Summary, FGHInventorySnapshot& Bag, int32& Taken);
}

// 已确认的击败资格跟随玩家。保留原抽取输入及已抽出的结果，不重新匹配后来接取的委托。
USTRUCT()
struct GALAXYHAVENGAMEPLAY_API FGHDeferredReward
{
    GENERATED_BODY()
    UPROPERTY() EGHMonsterSite Site = EGHMonsterSite::None;
    UPROPERTY() int32 MonsterId = 0;
    UPROPERTY() int32 Encounter = 0;
    UPROPERTY() int32 Serial = 0;
    UPROPERTY() int32 PlayerId = 0;
    UPROPERTY() int32 Accepted = 0;
    UPROPERTY() int32 TableId = 0;
    UPROPERTY() uint64 Seed = 0;
    UPROPERTY() FGHRewardDrop Drawn;

    // 同一场景的击败序号唯一，野外不同个体可能同时处于第一代。
    uint64 DrawId() const { return GH::Rewards::MakeDrawId(Site == EGHMonsterSite::Camp ? Serial : -Serial, PlayerId); }
    bool Matches(const FGHRewardDrop& Drop) const;
    bool Valid(int32 QuestCount) const;
};

// 每个世界的击败序号独立，重启后从头计数。入队即占号，补发不再访问现场。
struct GALAXYHAVENGAMEPLAY_API FGHDefeatReceipts
{
    bool Accept(EGHMonsterSite Site, int32 Serial);
private:
    int32 Camp = 0;
    int32 Field = 0;
};

struct GALAXYHAVENGAMEPLAY_API FGHRewardQueue
{
    DECLARE_DELEGATE_OneParam(FResume, UGHPlayerSession&);
    static FResume Resume;
    const FGHDeferredReward* Next(EGHMonsterSite Site) const;
    bool HasDeferred() const { return !Pending.IsEmpty(); }
    bool NeedsSave() const { return bDirty; }
    void AddDrop(const FGHRewardDrop& Drop, FGHLootSummary& Summary);
    bool CanCollect(const FGHLootSummary& Summary) const;
    void Collect(FGHLootSummary& Summary, int32 Taken);
    void Refresh(FGHLootSummary& Summary) const;
    FGHDefeatReceipts Receipts;

private:
    friend class UGHPlayerSession;
    friend class FGHQuestRewardsTest;
    friend struct FGHPlayerSlot;
    TArray<FGHDeferredReward> Pending;
    bool bDirty = false;
    int32 HeadIndex = 0;
    TArray<FGHRewardDrop> Drops;
};
