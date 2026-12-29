#include "Players/GHPlayerTransactions.h"
#include "Inventory/GHInventoryComponent.h"
#include "Production/GHProductionPlans.h"

EGHResult GH::Inventory::Equip(UGHPlayerSession& Session, const GH::Journey::Server::FContext& C)
{
    return Players::WithInventory(Session, C, false, [&](FGHInventorySnapshot& Bag)
    {
        return C.Intent.Action == EGHAction::CraftRecipe ? Production::Recipe(C.Selection.Line, Bag, Session.GetWorld())
            : InventoryResult(Bag.PlanSurveyPack(C.Intent.Action == EGHAction::Wear));
    }, [&]{ Session.InventoryChanged(); });
}
