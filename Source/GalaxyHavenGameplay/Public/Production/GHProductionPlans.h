#pragma once

#include "Production/GHProductionOrder.h"
#include "Shared/GHAction.h"

struct FGHInventorySnapshot;
struct FGHOffer;
struct FGHQuestLog;

namespace GH::Production
{
    // 即时制作一次提交原料和配方指定的装备，设施只扣除原料。
    GALAXYHAVENGAMEPLAY_API EGHResult Recipe(const FGHOffer* Line, FGHInventorySnapshot& Bag, const UWorld* World);
    GALAXYHAVENGAMEPLAY_API int32 WorkDurationMs(int32 BaseMs, const FGHQuestLog& Quests);
    GALAXYHAVENGAMEPLAY_API bool IsOrderIdle(EGHOrder Stage);
    inline bool CanStartOrder(const FGHProductionOrder& Order)
    {
        return IsOrderIdle(Order.Stage) && Order.Id != MAX_int32;
    }
    GALAXYHAVENGAMEPLAY_API bool CanCollectOrder(EGHOrder Stage);
    // 开工与领取同时修改候选库存和候选工单，任何一项失败都保留原值。
    GALAXYHAVENGAMEPLAY_API EGHResult PlanOrder(EGHAction Action, const FGHOffer* Line, int32 FacilityId,
        FGHInventorySnapshot& Bag, FGHProductionOrder& Order, const UWorld* World);
}
