#include "Resource/GHHarvest.h"
#include "Inventory/GHInventoryComponent.h"
#include "GameFramework/Actor.h"
#include "Debug/GHDebug.h"
#include <gametools/resource/harvest.hpp>

namespace GH::Resource
{
    using namespace GH::Inventory;
    using P = EGHParam;

    FHarvestReceipt::FCheck FHarvestReceipt::Admission;
    FHarvestReceipt::FConfirmed FHarvestReceipt::Confirmed;

    bool FHarvestReceipt::CanCommit(AActor& Player, int32 Previous, const FAmounts& Gains)
    {
        return Previous > 0 && Previous < MAX_int32 &&
            (!Admission.IsBound() || Admission.Execute(FHarvestReceipt{Player, Previous + 1, Gains}));
    }

    bool DepositHarvest(UGHInventoryComponent& Bag, int32 Previous, const FAmounts& Gains, FText& Error)
    {
        if (!FHarvestReceipt::CanCommit(*Bag.GetOwner(), Previous, Gains))
        {
            Error = INVTEXT("无法记录本次采集，资源未消耗");
            return false;
        }
        return Bag.ApplyMaterials(Gains, Previous, Error, EGrant::Gather);
    }

    void FHarvestReceipt::Publish(AActor& Player, int32 Previous, const FAmounts& Gains)
    {
        if (!Player.HasAuthority() || Player.GetNetMode() != NM_DedicatedServer ||
            Previous <= 0 || Previous >= MAX_int32 || Gains == FAmounts{}) return;
        const auto* Bag = Player.FindComponentByClass<UGHInventoryComponent>();
        if (!Bag || Bag->GetSnapshot().Revision != Previous + 1) return;
        Confirmed.Broadcast(FHarvestReceipt{Player, Bag->GetSnapshot().Revision, Gains});
    }

    EGHResult PlanHarvest(bool bWood, int32 Remaining, FGHInventorySnapshot& Bag, FHarvestPlan& Out,
        const UWorld* World, const FGHInventoryReservation& Pending)
    {
        const EResource Item = bWood ? Wood : Metal;
        const int32 Space = Bag.Limit(Item) - Bag.Quantity(Item);
        int32 Requested = int32(Debug::Read(World, bWood ? P::WoodYield : P::MetalYield));
        if (Remaining > 0) Requested = Pending.GatherLimit(Bag, Item, FMath::Min(Requested, Remaining), Space);
        const auto Plan = gametools::resource::plan_harvest(Remaining, Requested, 1, Space);
        if (Plan.status == gametools::resource::HarvestStatus::Depleted) return EGHResult::Depleted;
        if (Plan.status != gametools::resource::HarvestStatus::Success) return EGHResult::NoRoom;
        FAmounts Changes{};
        Changes[Item] = Plan.produced;
        const auto Result = InventoryResult(Bag.PlanMaterials(Changes));
        if (Result == EGHResult::Success) Out = {Plan.remaining_after, Changes};
        return Result;
    }
}
