#include "Players/GHPlayerSession.h"
#include "Net/UnrealNetwork.h"
#include "Production/GHProductionPlans.h"

UGHPlayerSession::UGHPlayerSession()
{
    SetIsReplicatedByDefault(true);
}

void UGHPlayerSession::RestorePlayer(FGHSessionSnapshot&& Saved)
{
    if (bBound || !GetOwner()->HasAuthority()) return;
    Journal = MoveTemp(Saved.Journal);
    Rewards = MoveTemp(Saved.Rewards);
    Rewards.Refresh(Journal.Loot);
    Journal.Camp = Saved.Camp.Get();
    Production.Restore(*this, Saved.Mill, Saved.RemainingSeconds);
    bBound = true;
}

void UGHPlayerSession::EnterCamp(AGHFieldStation& Camp)
{
    if (!bBound || !GetOwner()->HasAuthority() || Journal.Camp == &Camp) return;
    Journal.Camp = &Camp;
    Journal.FacilityChanged = ++Journal.Revision;
}

void UGHPlayerSession::ReleasePlayer(FGHSessionSnapshot& Out)
{
    if (!bBound) return;
    bBound = false;
    Out.RemainingSeconds = Production.Stop(*this);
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
    if (GetOwner()->HasAuthority()) Production.Stop(*this);
    Super::EndPlay(Reason);
}

bool FGHJournal::CanAdvance(TOptional<EGHAction> Action) const
{
    return Revision < MAX_int32 - GH::Production::ReservedRevisions(Order.Stage, Mill != nullptr, Action);
}
