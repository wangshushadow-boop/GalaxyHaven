#include "Action/GHJourneyCommands.h"
#include "Inventory/GHInventoryComponent.h"

EGHResult GH::Inventory::Equip(const GH::Journey::Server::FContext& C)
{
    auto* Bag = UGHInventoryComponent::ForPlayer(C.Player);
    if (!Bag) return EGHResult::Invalid;
    const auto& Intent = C.Intent;
    return Bag->ChangeWearables(C.Authority, Intent.Inventory, Intent.Layout, [&](FGHInventorySnapshot& Next)
    {
        return Next.PlanEquipment(Intent.EquipmentSlot, Intent.Action == EGHAction::Wear);
    });
}
