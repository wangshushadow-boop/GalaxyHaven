#include "Players/GHPlayerTransactions.h"
#include "Inventory/GHInventoryComponent.h"
#include "Resource/GHHarvest.h"

EGHResult GH::Resource::Gather(UGHPlayerSession& Session, const GH::Journey::Server::FContext& C)
{
    const bool bWood = C.Intent.Action == EGHAction::Harvest;
    auto* Camp = C.Journal.Camp.Get();
    int32 Remaining = 0;
    return Players::WithInventory(Session, C, true, [&](FGHInventorySnapshot& Bag)
    {
        if (C.Intent.Resource != Camp->Revision || Camp->Revision == MAX_int32) return EGHResult::Stale;
        return Harvest(bWood, bWood ? Camp->Wood : Camp->Metal, Bag, Remaining, Session.GetWorld());
    }, [&]
    {
        Camp->Take(bWood, Remaining);
        Session.InventoryChanged();
    });
}
