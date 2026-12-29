#pragma once

#include "Inventory/GHBagSlots.h"

namespace GH::Equipment
{
    int32 BonusSlots(TConstArrayView<FGHBagSlot> Slots);
    // 穿戴规则决定新容量，格位移交与缩容由库存一次完成。
    TOptional<int32> CapacityAfterChange(TConstArrayView<FGHBagSlot> Slots, int32 From, int32 To);
}
