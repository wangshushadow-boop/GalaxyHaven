#pragma once

#include "Inventory/GHBagSlots.h"
#include "Planet/GHEquipment.h"

namespace GH::Pack
{
    // 按手持枚举排列，背包保留既有编号。客户端点选和服务端查验共用同一张表。
    inline constexpr EEntry HandEntries[] = {
        EEntry::Empty, EEntry::Dig, EEntry::Fill, EEntry::Tunnel, EEntry::Gun, EEntry::Sword, EEntry::Bow
    };
    static_assert(UE_ARRAY_COUNT(HandEntries) == int32(EGHHeldItem::Bow) + 1);

    inline EEntry HandEntry(EGHHeldItem Item)
    {
        return int32(Item) < UE_ARRAY_COUNT(HandEntries) ? HandEntries[int32(Item)] : EEntry::Empty;
    }

    inline EGHHeldItem HandItem(EEntry Entry)
    {
        for (int32 I = 1; I < UE_ARRAY_COUNT(HandEntries); ++I)
            if (HandEntries[I] == Entry) return EGHHeldItem(I);
        return EGHHeldItem::Empty;
    }
}
