#include "Players/GHInventoryReservations.h"
#include "Inventory/GHInventoryComponent.h"
#include "Players/GHPlayerSession.h"
#include "Production/GHProductionPlans.h"

namespace GH::Players
{
    static FGHInventoryReservation Pending(const FGHQuestProgress& Quest, const FGHProductionOrder& Order)
    {
        auto Result = Production::DeliveryFor(Order);
        Result.Item = Quest.Material;
        Result.Repeated = Quest.RemainingGather();
        return Result;
    }

    FGHInventoryReservation PendingGrants(const FGHJournal& Journal)
    {
        return Pending(Journal.Quest, Journal.Order);
    }

    EGHResult CheckInventory(const FGHInventorySnapshot& Bag, const FGHQuestProgress& Quest,
        const FGHProductionOrder& Order)
    {
        return Inventory::InventoryResult(Pending(Quest, Order).Check(Bag));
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
