#pragma once

#include "Production/GHProductionPlans.h"

struct FGHInventoryReservation;

// 模块内的阶段转换与交付预留。客户端和专服只通过 PlanOrder 试算开工与领取。
namespace GH::Production
{
    int64 ReservedRevisions(const FGHProductionState& Production, TOptional<EGHAction> Action);
    EGHResult StartOrder(const FGHOffer* Line, int32 FacilityId,
        FGHInventorySnapshot& Bag, FGHProductionOrder& Order, const UWorld* World);
    EGHResult CollectOrder(FGHProductionOrder& Order, FGHInventorySnapshot& Bag);

    // 调整容量和工厂失稳时只认开工快照。
    bool OrderFits(const FGHProductionOrder& Order, int32 Item, int32 Limit);
    void ReserveOrder(FGHInventoryReservation& Pending, const FGHProductionOrder& Order);
    EGHOrder FinishOrder(EGHOrder Stage, bool bFacilityAvailable);
}
