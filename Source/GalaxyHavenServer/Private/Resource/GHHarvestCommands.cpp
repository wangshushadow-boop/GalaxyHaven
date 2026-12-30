#include "Players/GHPlayerTransactions.h"
#include "Inventory/GHInventoryComponent.h"
#include "Facility/GHFieldStation.h"

EGHResult GH::Resource::Gather(UGHPlayerSession& Session, const GH::Journey::Server::FContext& C)
{
    const int32 Slot = CampSlot(C.Intent.Action);
    if (Slot == INDEX_NONE) return EGHResult::Invalid;
    auto* Camp = C.Journal.Camp.Get();
    FHarvestPlan Plan;
    return Players::WithInventory(Session, C, true, [&](FGHInventorySnapshot& Bag)
    {
        if (C.Intent.Resource != Camp->Revision || Camp->Revision == MAX_int32) return EGHResult::Stale;
        const auto Result = PlanHarvest(CampSources[Slot], Camp->Remaining(C.Intent.Action), Bag, Plan, Session.GetWorld(),
            C.Journal.PendingGrants());
        if (Result != EGHResult::Success) return Result;
        return FHarvestReceipt::CanCommit(*Session.GetOwner(), C.Intent.Inventory, Plan.Gains)
            ? EGHResult::Success : EGHResult::JournalLimit;
    }, [&]
    {
        // 此时库存已写入。完成点位结算后才通知观察者，进度改变时由任务更新玩家日志。
        Camp->Take(Slot, Plan.Remaining);
        FHarvestReceipt::Publish(*Session.GetOwner(), C.Intent.Inventory, Plan.Gains);
    });
}
