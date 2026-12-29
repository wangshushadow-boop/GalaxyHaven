#include "Resource/GHHarvest.h"
#include "Inventory/GHInventoryComponent.h"
#include "Debug/GHDebug.h"
#include <gametools/resource/harvest.hpp>

namespace GH::Resource
{
    using namespace GH::Inventory;
    using P = EGHParam;

    EGHResult Harvest(bool bWood, int32 Remaining, FGHInventorySnapshot& Bag, int32& After, const UWorld* World)
    {
        const EResource Item = bWood ? Wood : Metal;
        const int32 Requested = int32(Debug::Read(World, bWood ? P::WoodYield : P::MetalYield));
        const auto Plan = gametools::resource::plan_harvest(Remaining, Requested, 1, Bag.Limit(Item) - Bag.Quantity(Item));
        if (Plan.status == gametools::resource::HarvestStatus::Depleted) return EGHResult::Depleted;
        if (Plan.status != gametools::resource::HarvestStatus::Success) return EGHResult::NoRoom;
        FAmounts Changes{};
        Changes[Item] = Plan.produced;
        const auto Result = InventoryResult(Bag.PlanMaterials(Changes));
        if (Result == EGHResult::Success) After = Plan.remaining_after;
        return Result;
    }
}
