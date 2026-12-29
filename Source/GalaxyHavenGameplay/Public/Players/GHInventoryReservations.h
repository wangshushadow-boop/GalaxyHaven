#pragma once

#include "Shared/GHResult.h"

struct FGHInventorySnapshot;
struct FGHInventoryReservation;
struct FGHJournal;
struct FGHQuestProgress;
struct FGHProductionOrder;

namespace GH::Players
{
    GALAXYHAVENGAMEPLAY_API FGHInventoryReservation PendingGrants(const FGHJournal& Journal);

    // 接取委托、开工、领取与调参时，用候选状态复核两项权益能否按顺序结算。
    GALAXYHAVENGAMEPLAY_API EGHResult CheckInventory(const FGHInventorySnapshot& Bag,
        const FGHQuestProgress& Quest, const FGHProductionOrder& Order);
}
