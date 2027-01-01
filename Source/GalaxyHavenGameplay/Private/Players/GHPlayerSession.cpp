#include "Players/GHPlayerSession.h"
#include "Inventory/GHInventoryComponent.h"
#include "Data/GHBusinessDefaults.h"
#include "Engine/World.h"
#include "Net/UnrealNetwork.h"
#include "Production/GHOrderRules.h"
#include "TimerManager.h"

UGHPlayerSession::UGHPlayerSession()
{
    SetIsReplicatedByDefault(true);
}

void UGHPlayerSession::BeginPlay()
{
    Super::BeginPlay();
    if (!GetOwner()->HasAuthority()) BindInventory();
}

void UGHPlayerSession::RestorePlayer(FGHSessionSnapshot&& Saved)
{
    if (bBound || !GetOwner()->HasAuthority()) return;
    Journal = MoveTemp(Saved.Journal);
    if (!Journal.Wallet.RentGoal) Journal.Wallet.RentGoal = GetDefault<UGHOfferTuning>()->FirstRentGoal;
    JoinedAt = FPlatformTime::Seconds();
    Rewards = MoveTemp(Saved.Rewards);
    Rewards.Refresh(Journal.Loot);
    Journal.Camp = Saved.Camp.Get();
    auto* Bag = BindInventory();
    Work.Restore(*this, Saved.Production);
    const bool bRebinding = Binding != 0;
    if (!++Binding) ++Binding;
    bBound = true;
    if (bRebinding) OnRebound.ExecuteIfBound();
    if (Rewards.HasDeferred()) FGHRewardQueue::Resume.ExecuteIfBound(*this);
    if (Bag) Bag->SyncStock.ExecuteIfBound(true);
}

int64 UGHPlayerSession::PlayedMs() const
{
    // 换星和退出先保存本段时长。新会话只恢复累计值，不跨进程保存单调时钟。
    const int64 Current = bBound ? int64((FPlatformTime::Seconds() - JoinedAt) * 1000.) : 0;
    return Journal.Wallet.PlayedMs + FMath::Min(Current, MAX_int64 - Journal.Wallet.PlayedMs);
}

void FGHJournal::SettleBalance(int64 Balance, int64 ElapsedMs)
{
    ++Revision;
    if (Balance != Wallet.Balance) WalletChanged = Revision;
    Wallet.Settle(Balance, !Skills.Learned.IsEmpty(), ElapsedMs);
}

void UGHPlayerSession::CommitWallet(const FGHWallet& Wallet)
{
    Journal.SettleBalance(Wallet.Balance, PlayedMs());
}

void UGHPlayerSession::CommitLearning(FGHSkillBook&& Skills, const FGHWallet& Wallet)
{
    Journal.Skills = MoveTemp(Skills);
    CommitWallet(Wallet);
}

void UGHPlayerSession::CommitQuest(FGHQuestLog&& Quest, const FGHWallet& Wallet)
{
    Journal.Quest = MoveTemp(Quest);
    CommitWallet(Wallet);
    Journal.QuestChanged = Journal.Revision;
}

void UGHPlayerSession::CollectReward(int32 Taken)
{
    Rewards.Collect(Journal.Loot, Taken);
    Journal.LootChanged = ++Journal.Revision;
}

void UGHPlayerSession::ReleasePlayer(FGHSessionSnapshot& Out)
{
    if (!bBound) return;
    Journal.Wallet.PlayedMs = PlayedMs();
    bBound = false;
    PendingFarmEvents.Reset();
    bFarmRetry = false;
    if (RewardTimer.IsValid()) GetWorld()->GetTimerManager().ClearTimer(RewardTimer);
    Work.Pause(*this, &Out.Production);
    Out.Camp = Journal.Camp.Get();
    Journal.Camp = nullptr;
    Journal.Loot = {};
    Out.Journal = MoveTemp(Journal);
    Out.Rewards = MoveTemp(Rewards);
    Journal = {};
    Rewards = {};
}

void UGHPlayerSession::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME_CONDITION(UGHPlayerSession, Journal, COND_OwnerOnly);
}

void UGHPlayerSession::EndPlay(const EEndPlayReason::Type Reason)
{
    if (RewardTimer.IsValid()) GetWorld()->GetTimerManager().ClearTimer(RewardTimer);
    if (bBound && GetOwner()->HasAuthority()) Work.Pause(*this);
    Super::EndPlay(Reason);
}

bool FGHJournal::CanAdvance(TOptional<EGHAction> Action, const FGHQuestLog* NextQuest) const
{
    int64 Pending = (NextQuest ? *NextQuest : Quest).ReservedRevisions();
    if (!NextQuest && Action == EGHAction::TurnIn && Pending > 0) --Pending;
    return Revision + Pending < MAX_int32 - GH::Production::ReservedRevisions(Production, Action);
}
