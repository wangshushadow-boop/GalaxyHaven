#include "Players/GHPlayerTransactions.h"
#include "Inventory/GHInventoryComponent.h"

EGHResult GH::Inventory::Equip(UGHPlayerSession& Session, const GH::Journey::Server::FContext& C)
{
    return Players::WithInventory(Session, C, false, [&](FGHInventorySnapshot& Bag)
    {
        return InventoryResult(Bag.PlanEquipment(C.Intent.EquipmentSlot, C.Intent.Action == EGHAction::Wear));
    }, [&]{ Session.InventoryChanged(); });
}
