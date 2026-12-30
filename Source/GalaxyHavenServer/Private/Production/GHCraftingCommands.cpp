#include "Players/GHPlayerTransactions.h"
#include "Inventory/GHInventoryComponent.h"
#include "Data/GHOfferCatalog.h"
#include "Production/GHProductionPlans.h"

EGHResult GH::Production::CraftRecipe(UGHPlayerSession& Session, const GH::Journey::Server::FContext& C)
{
    return Players::WithInventory(Session, C, false, [&](FGHInventorySnapshot& Bag)
    {
        if (!C.Selection.Line || !C.Journal.Quest.Unlocks(C.Selection.Line->RequiredQuest)) return EGHResult::Blocked;
        return Recipe(C.Selection.Line, Bag, Session.GetWorld());
    }, [&]{ Session.InventoryChanged(); });
}

EGHResult GH::Production::CraftStock(UGHPlayerSession& Session, const GH::Journey::Server::FContext& C)
{
    const auto& Stock = C.Intent.Stock;
    return Players::WithInventory(Session, C, true, [&](FGHInventorySnapshot& Bag)
    {
        return Inventory::InventoryResult(Bag.PlanStockCraft(Stock.Material, EGHShape(Stock.Shape), Stock.Count));
    }, [&]{ Session.InventoryChanged(); });
}
