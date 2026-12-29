#pragma once

#include "Components/ActorComponent.h"
#include "Abilities/GHSkillBook.h"
#include "Economy/GHWallet.h"
#include "Facility/GHFieldStation.h"
#include "Production/GHProductionOrder.h"
#include "Production/GHProductionRuntime.h"
#include "Quest/GHQuestProgress.h"
#include "Rewards/GHRewardQueue.h"
#include "Shared/GHAction.h"
#include "GHPlayerSession.generated.h"

// 单份拥有者快照。各域分别准备变更，跨域操作成功后仅推进一次版本。
USTRUCT()
struct GALAXYHAVENGAMEPLAY_API FGHJournal
{
    GENERATED_BODY()
    UPROPERTY() int32 Revision = 1;
    bool CanAdvance(TOptional<EGHAction> Action = {}) const;
    // 只在专服记录这些数据最后变更时的日志版本。客户端仍只提交自己读到的 Revision。
    UPROPERTY(NotReplicated) int32 WalletChanged = 1;
    UPROPERTY(NotReplicated) int32 QuestChanged = 1;
    UPROPERTY(NotReplicated) int32 LootChanged = 1;
    UPROPERTY(NotReplicated) int32 FacilityChanged = 1;
    UPROPERTY() FGHWallet Wallet;
    UPROPERTY() FGHQuestProgress Quest;
    UPROPERTY() FGHProductionOrder Order;
    UPROPERTY() FGHLootSummary Loot;
    UPROPERTY() FGHSkillBook Skills;
    UPROPERTY() TObjectPtr<AGHFieldStation> Camp;
    UPROPERTY() TObjectPtr<AGHFieldStation> Mill;
};

// 离线时只借用世界中的设施。连接回执和角色交互目标不随玩家交接。
struct FGHSessionSnapshot
{
    FGHJournal Journal;
    FGHRewardQueue Rewards;
    TWeakObjectPtr<AGHFieldStation> Camp;
    TWeakObjectPtr<AGHFieldStation> Mill;
    float RemainingSeconds = 0.f;
};

// 与连接和当前角色无关的权益由玩家会话交接。动作和网络回执不进入离线数据。
UCLASS()
class GALAXYHAVENGAMEPLAY_API UGHPlayerSession : public UActorComponent
{
    GENERATED_BODY()
public:
    UGHPlayerSession();
    void RestorePlayer(FGHSessionSnapshot&& Saved);
    void ReleasePlayer(FGHSessionSnapshot& Out);
    void EnterCamp(AGHFieldStation& Camp);
    bool IsBound() const { return bBound; }
    virtual void EndPlay(const EEndPlayReason::Type Reason) override;
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& Out) const override;
    const FGHJournal& State() const { return Journal; }

private:
    friend class FGHPlayerTransactions;
    friend class FGHProductionService;
    friend struct FGHProductionRuntime;
    friend class FGHQuestRewards;
    friend class FGHOrderLossTest;
    friend class FGHMeleeContactTest;
    friend class FGHQuestRewardsTest;
    friend class FGHProductionPoseTest;

    UPROPERTY(Replicated) FGHJournal Journal;
    FGHRewardQueue Rewards;
    FGHProductionRuntime Production;
    bool bBound = false;
};
