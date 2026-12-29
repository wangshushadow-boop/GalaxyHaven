#pragma once

#include "Shared/GHResult.h"

struct FGHInventorySnapshot;
struct FGHInventoryReservation;
struct FGHJournal;
struct FGHQuestLog;
struct FGHProductionState;
struct FGHWorkplace;

namespace GH::Players
{
    // 候选只替换一个工位，不拷贝其余工单。返回的材料视图只用于本次同步试算。
    GALAXYHAVENGAMEPLAY_API FGHInventoryReservation PendingGrants(const FGHJournal& Journal,
        const FGHWorkplace* Candidate = nullptr);

    // 接取委托、开工、领取与调参时，复核所有未结算权益。
    GALAXYHAVENGAMEPLAY_API EGHResult CheckInventory(const FGHInventorySnapshot& Bag,
        const FGHQuestLog& Quest, const FGHProductionState& Production);
}
