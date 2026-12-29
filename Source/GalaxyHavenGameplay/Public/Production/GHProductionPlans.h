#pragma once

#include "Production/GHProductionOrder.h"
#include "Shared/GHAction.h"

struct FGHInventorySnapshot;
struct FGHInventoryReservation;
struct FGHOffer;

namespace GH::Production
{
    // 即时制作一次提交原料和配方指定的装备，设施只扣除原料。
    GALAXYHAVENGAMEPLAY_API EGHResult Recipe(const FGHOffer* Line, FGHInventorySnapshot& Bag, const UWorld* World);
    GALAXYHAVENGAMEPLAY_API bool CanStartOrder(EGHOrder Stage);
    GALAXYHAVENGAMEPLAY_API bool CanCollectOrder(EGHOrder Stage);
    GALAXYHAVENGAMEPLAY_API int32 ReservedRevisions(EGHOrder Stage, bool bHasMill, TOptional<EGHAction> Action);
    // 开工与领取同时修改候选库存和候选工单，任何一项失败都保留原值。
    GALAXYHAVENGAMEPLAY_API EGHResult PlanOrder(EGHAction Action, const FGHOffer* Line, int32 FacilityId,
        FGHInventorySnapshot& Bag, FGHProductionOrder& Order, const UWorld* World);
    GALAXYHAVENGAMEPLAY_API EGHResult StartOrder(const FGHOffer* Line, int32 FacilityId,
        FGHInventorySnapshot& Bag, FGHProductionOrder& Order, const UWorld* World);
    GALAXYHAVENGAMEPLAY_API EGHResult CollectOrder(FGHProductionOrder& Order, FGHInventorySnapshot& Bag);

    // 调整容量和工厂失稳时只认开工快照。
    GALAXYHAVENGAMEPLAY_API bool OrderFits(const FGHProductionOrder& Order, int32 Item, int32 Limit);
    GALAXYHAVENGAMEPLAY_API FGHInventoryReservation DeliveryFor(const FGHProductionOrder& Order);
    GALAXYHAVENGAMEPLAY_API EGHOrder FinishOrder(EGHOrder Stage, bool bFacilityAvailable);
}
