#include "Resource/GHHarvest.h"
#include "Inventory/GHInventoryComponent.h"
#include "Debug/GHDebug.h"
#include <gametools/resource/harvest.hpp>

namespace GH::Resource
{
    using namespace GH::Inventory;

    int32 FCampSource::Quantity(const UWorld* World) const { return int32(Debug::Read(World, YieldParam)); }

    EGHResult PlanHarvest(const FCampSource& Source, int32& Remaining, FGHInventorySnapshot& Bag,
        const UWorld* World, const FGHInventoryReservation& Pending)
    {
        const auto Item = Source.Item;
        int32 Requested = Source.Quantity(World);
        const int32 Space = Bag.Limit(Item) - Bag.Quantity(Item);
        if (Remaining > 0) Requested = Pending.GatherLimit(Bag, Item, FMath::Min(Requested, Remaining), Space);
        const auto Plan = gametools::resource::plan_harvest(Remaining, Requested, 1, Space);
        if (Plan.status == gametools::resource::HarvestStatus::Depleted) return EGHResult::Depleted;
        if (Plan.status != gametools::resource::HarvestStatus::Success) return EGHResult::NoRoom;
        FAmounts Changes{};
        Changes[Item] = Plan.produced;
        const auto Result = InventoryResult(Bag.PlanMaterials(Changes));
        if (Result == EGHResult::Success) Remaining = Plan.remaining_after;
        return Result;
    }
}
