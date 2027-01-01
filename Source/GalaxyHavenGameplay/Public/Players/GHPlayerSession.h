#pragma once

#include "Components/ActorComponent.h"
#include "Abilities/GHSkillBook.h"
#include "Economy/GHWallet.h"
#include "Facility/GHFieldStation.h"
#include "Inventory/GHMaterials.h"
#include "Production/GHProductionRuntime.h"
#include "Engine/TimerHandle.h"
#include "Quest/GHQuestProgress.h"
#include "Rewards/GHRewardQueue.h"
#include "Shared/GHAction.h"
#include "Galaxy/GHTransit.h"
#include "GHPlayerSession.generated.h"

struct FGHActorAuthority;
struct FGHInventoryReservation;
struct FGHInventorySnapshot;
struct FGHCharacterRecord;
class UGHInventoryComponent;

// 单份拥有者快照。各域分别准备变更，跨域操作成功后仅推进一次版本。
USTRUCT()
struct GALAXYHAVENGAMEPLAY_API FGHJournal
{
    GENERATED_BODY()
    UPROPERTY() int32 Revision = 1;
    bool CanAdvance(TOptional<EGHAction> Action = {}, const FGHQuestLog* NextQuest = nullptr) const;
    // 只替换本次试算的工位或委托。工单材料视图只在同步试算期间有效。
    FGHInventoryReservation PendingGrants(const FGHWorkplace* Candidate = nullptr, const FGHQuestLog* NextQuest = nullptr) const;
    // 结算只试算背包与余额。必须用在线日志复核异地工单，存档快照已拆出这些预留。
    EGHResult PlanSettlement(FGHInventorySnapshot& Bag, int64 Coins, const GH::Inventory::FAmounts& Materials,
        int64& Balance) const;
    // 只在专服记录这些数据最后变更时的日志版本。客户端仍只提交自己读到的 Revision。
    void SettleBalance(int64 Balance, int64 ElapsedMs);
    UPROPERTY(NotReplicated) int32 WalletChanged = 1;
    UPROPERTY(NotReplicated) int32 QuestChanged = 1;
    UPROPERTY(NotReplicated) int32 LootChanged = 1;
    UPROPERTY(NotReplicated) int32 FacilityChanged = 1;
    UPROPERTY() FGHWallet Wallet;
    UPROPERTY() FGHShipState Ship;
    UPROPERTY() FGHQuestLog Quest;
    UPROPERTY() FGHProductionState Production;
    UPROPERTY() FGHLootSummary Loot;
    UPROPERTY() FGHSkillBook Skills;
    UPROPERTY() TObjectPtr<AGHFieldStation> Camp;
};

// 离线时只借用世界中的设施。连接回执和角色交互目标不随玩家交接。
struct FGHSessionSnapshot
{
    FGHJournal Journal;
    FGHRewardQueue Rewards;
    TWeakObjectPtr<AGHFieldStation> Camp;
    TMap<int32, FGHPausedWork> Production;
};

// 与连接和当前角色无关的权益由玩家会话交接。动作和网络回执不进入离线数据。
UCLASS()
class GALAXYHAVENGAMEPLAY_API UGHPlayerSession : public UActorComponent
{
    GENERATED_BODY()
public:
    UGHPlayerSession();
    virtual void BeginPlay() override;
    FSimpleDelegate OnRebound;
    void ObserveBinding(uint32 Current);
    void RestorePlayer(FGHSessionSnapshot&& Saved);
    // 结清射手的到期效果后保存，再拆出会话。保存失败仍释放，调用者丢弃未写入的快照。
    bool ReleasePlayer(FGHSessionSnapshot& Out, TFunctionRef<bool()> Save = [] { return true; });
    bool IsReleasing() const { return bReleasing; }
    void EnterCamp(AGHFieldStation& Camp);
    bool IsBound() const { return bBound; }
    // 同一组件重新承接角色时，离开前的异步作业和回执不再有效。
    uint32 BindingId() const { return bBound ? Binding : 0; }
    int64 PlayedMs() const;
    virtual void EndPlay(const EEndPlayReason::Type Reason) override;
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& Out) const override;
    const FGHJournal& State() const { return Journal; }
    const FGHRewardQueue& RewardQueue() const { return Rewards; }
    const FGHDeferredReward* DeferReward(FGHDeferredReward Event,
        TFunctionRef<TOptional<FGHRewardDrop>(const FGHDeferredReward&)> Draw);
    void ScheduleRewardRetry();
    bool CommitReward(const FGHDeferredReward& Event, const TOptional<FGHRewardDrop>& Redraw);

    // 仅在专服完成校验和规划后提交。一次操作只发布一次版本。
    bool BurnFuel(const FGHActorAuthority& Authority);
    void CommitWallet(const FGHWallet& Wallet);
    void PublishSettlement(const FGHJournal& Saved);
    void PublishRewards(FGHCharacterRecord& Saved);
    FString TendFarm(UGHInventoryComponent& Inventory, EGHFarmAction Action);
    void MarkSaved() { PendingFarmEvents.Reset(); Rewards.bDirty = false; }
    void CommitLearning(FGHSkillBook&& Skills, const FGHWallet& Wallet);
    void CommitQuest(FGHQuestLog&& Quest, const FGHWallet& Wallet);
    void CollectReward(int32 Taken);
    void InventoryChanged() { ++Journal.Revision; }
    void CommitOrder(int32 PlaceId, FGHProductionOrder&& Order);
    void InstallMill(AGHFieldStation& Mill);
    void OnFacilityRemoved(const AGHFieldStation& Station);

private:
    friend struct FGHProductionRuntime;
    friend struct FGHPlayerSlot;
    friend class FGHOrderLossTest;
    friend class FGHMeleeContactTest;
    friend class FGHQuestRewardsTest;
    friend class FGHProductionPoseTest;

    UPROPERTY(Replicated) FGHJournal Journal;
    FGHRewardQueue Rewards;
    TArray<FGHFarmEvent> PendingFarmEvents;
    bool bFarmRetry = false;
    FTimerHandle RewardTimer;
    FGHProductionRuntime Work;
    UGHInventoryComponent* BindInventory();
    void AdvanceFarm(UGHInventoryComponent& Inventory, bool bStockChanged);
    int64 AuthorizedFarmTime(const UGHInventoryComponent& Inventory) const;
    FString ApplyFarm(UGHInventoryComponent& Inventory, TOptional<EGHFarmAction> Action, int64 Now);
    EGHResult CommitTransfer(UGHInventoryComponent& Inventory, const FGHActorAuthority& Author,
        TFunctionRef<EGHResult(FGHInventorySnapshot&)> Transfer, TFunctionRef<bool()> InReach);
    EGHResult CommitHarvest(const FGHInventorySnapshot& Before, const FGHInventorySnapshot& Next);
    double JoinedAt = 0.;
    uint32 Binding = 0;
    bool bBound = false;
    bool bReleasing = false;
};
