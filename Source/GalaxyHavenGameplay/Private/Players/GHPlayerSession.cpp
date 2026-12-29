#include "Players/GHPlayerSession.h"
#include "Engine/World.h"
#include "Net/UnrealNetwork.h"
#include "Production/GHProductionPlans.h"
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
    RestoreProduction(Saved.Mill, Saved.RemainingSeconds);
    bBound = true;
    if (Rewards.HasDeferred()) FGHRewardQueue::Resume.ExecuteIfBound(*this);
}

void UGHPlayerSession::EnterCamp(AGHFieldStation& Camp)
{
    if (!bBound || !GetOwner()->HasAuthority() || Journal.Camp == &Camp || !Journal.CanAdvance()) return;
    Journal.Camp = &Camp;
    Journal.FacilityChanged = ++Journal.Revision;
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

void UGHPlayerSession::CommitQuest(FGHQuestProgress&& Quest, FGHWallet Wallet)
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
    Out.RemainingSeconds = StopProduction();
    Out.Camp = Journal.Camp.Get();
    Out.Mill = Journal.Mill.Get();
    Journal.Camp = Journal.Mill = nullptr;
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
    if (GetOwner()->HasAuthority()) StopProduction();
    Super::EndPlay(Reason);
}

bool FGHJournal::CanAdvance(TOptional<EGHAction> Action, const FGHQuestProgress* NextQuest) const
{
    const int64 Pending = Action == EGHAction::TurnIn ? 0 : (NextQuest ? *NextQuest : Quest).ReservedRevisions();
    return Revision + Pending < MAX_int32 - GH::Production::ReservedRevisions(Order.Stage, Mill != nullptr, Action);
}
