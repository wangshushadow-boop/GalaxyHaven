#include "Players/GHPlayerTransactions.h"
#include "Inventory/GHInventoryComponent.h"
#include "Facility/GHFieldStation.h"

EGHResult GH::Resource::Gather(UGHPlayerSession& Session, const GH::Journey::Server::FContext& C)
{
    const int32 Slot = CampSlot(C.Intent.Action);
    if (Slot == INDEX_NONE) return EGHResult::Invalid;
    auto* Camp = C.Journal.Camp.Get();
    int32 Remaining = 0;
    return Players::WithInventory(Session, C, true, [&](FGHInventorySnapshot& Bag)
    {
        if (C.Intent.Resource != Camp->Revision || Camp->Revision == MAX_int32) return EGHResult::Stale;
        Remaining = Camp->Remaining(C.Intent.Action);
        return PlanHarvest(CampSources[Slot], Remaining, Bag, Session.GetWorld(), C.Journal.PendingGrants());
    }, [&]{ Camp->Take(Slot, Remaining); });
}
