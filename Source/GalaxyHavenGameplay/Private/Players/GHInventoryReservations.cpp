#include "Players/GHInventoryReservations.h"
#include "Inventory/GHInventoryComponent.h"
#include "Players/GHPlayerSession.h"
#include "Production/GHOrderRules.h"

namespace GH::Players
{
    static FGHInventoryReservation Reserve(const FGHQuestLog& Quest, const FGHProductionState& Production,
        const FGHWorkplace* Candidate)
    {
        FGHInventoryReservation Result;
        Result.Gather = Quest.GatherNeeds();
        Production.ForEachOrder([&](const auto& Order){ GH::Production::ReserveOrder(Result, Order); }, Candidate);
        return Result;
    }

    FGHInventoryReservation PendingGrants(const FGHJournal& Journal, const FGHWorkplace* Candidate)
    {
        return Reserve(Journal.Quest, Journal.Production, Candidate);
    }

    EGHResult CheckInventory(const FGHInventorySnapshot& Bag, const FGHQuestLog& Quest,
        const FGHProductionState& Production)
    {
        return Inventory::InventoryResult(Reserve(Quest, Production, nullptr).Check(Bag));
    }
}

void UGHPlayerSession::BindInventory()
{
    if (auto* Bag = GetOwner()->FindComponentByClass<UGHInventoryComponent>())
        Bag->Reservations.BindWeakLambda(this, [this]
        {
            return GH::Players::PendingGrants(Journal);
        });
}
