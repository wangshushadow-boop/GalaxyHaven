#include "Players/GHPlayerSession.h"
#include "Inventory/GHInventoryComponent.h"
#include "Production/GHOrderRules.h"

FGHInventoryReservation FGHJournal::PendingGrants(const FGHWorkplace* Candidate, const FGHQuestLog* NextQuest) const
{
    FGHInventoryReservation Result;
    Result.Gather = (NextQuest ? *NextQuest : Quest).GatherNeeds();
    Production.ForEachOrder([&](const auto& Order){ GH::Production::ReserveOrder(Result, Order); }, Candidate);
    return Result;
}

void UGHPlayerSession::BindInventory()
{
    if (auto* Bag = GetOwner()->FindComponentByClass<UGHInventoryComponent>())
        Bag->Reservations.BindWeakLambda(this, [this]{ return Journal.PendingGrants(); });
}
