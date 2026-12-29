#include "Players/GHPlayerTransactions.h"
#include "Inventory/GHInventoryComponent.h"

EGHResult GH::Production::CraftStock(UGHPlayerSession& Session, const GH::Journey::Server::FContext& C)
{
    const auto& Stock = C.Intent.Stock;
    return Players::WithInventory(Session, C, true, [&](FGHInventorySnapshot& Bag)
    {
        return Inventory::InventoryResult(Bag.PlanStockCraft(Stock.Material, EGHShape(Stock.Shape), Stock.Count));
    }, [&]{ Session.InventoryChanged(); });
}
