#include "Players/GHPlayerSession.h"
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
    Rewards = MoveTemp(Saved.Rewards);
    Rewards.Refresh(Journal.Loot);
    Journal.Camp = Saved.Camp.Get();
    BindInventory();
    Work.Restore(*this, Saved.Production);
    bBound = true;
    if (Rewards.HasDeferred()) FGHRewardQueue::Resume.ExecuteIfBound(*this);
}

void UGHPlayerSession::CommitWallet(FGHWallet Wallet)
{
    ++Journal.Revision;
    if (Wallet.Balance == Journal.Wallet.Balance) return;
    Journal.Wallet = Wallet;
    Journal.WalletChanged = Journal.Revision;
}

void UGHPlayerSession::CommitLearning(FGHSkillBook&& Skills, FGHWallet Wallet)
{
    Journal.Skills = MoveTemp(Skills);
    CommitWallet(Wallet);
}

void UGHPlayerSession::CommitQuest(FGHQuestLog&& Quest, FGHWallet Wallet)
{
    Journal.Quest = MoveTemp(Quest);
    CommitWallet(Wallet);
    Journal.QuestChanged = Journal.Revision;
}

void UGHPlayerSession::CollectReward()
{
    Rewards.Collect(Journal.Loot);
    Journal.LootChanged = ++Journal.Revision;
}

void UGHPlayerSession::ReleasePlayer(FGHSessionSnapshot& Out)
{
    if (!bBound) return;
    bBound = false;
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
