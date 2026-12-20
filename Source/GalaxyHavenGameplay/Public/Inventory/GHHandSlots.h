#pragma once

#include "Inventory/GHItemCatalog.h"

namespace GH::Pack
{
    // 旧快捷键取行为对应的默认条目。相同行为的变体使用背包中的实际编号。
    inline constexpr EEntry HandEntries[] = {
        EEntry::Empty, EEntry::Dig, EEntry::Fill, EEntry::Tunnel, EEntry::Gun, EEntry::Sword, EEntry::Bow
    };
    static_assert(UE_ARRAY_COUNT(HandEntries) == int32(EGHHeldItem::Bow) + 1);

    inline EEntry HandEntry(EGHHeldItem Item)
    {
        if (Item == EGHHeldItem::Firearm) return EEntry::Rifle;
        return int32(Item) < UE_ARRAY_COUNT(HandEntries) ? HandEntries[int32(Item)] : EEntry::Empty;
    }

    inline EGHHeldItem HandItem(EEntry Entry)
    {
        const auto* Item = FindItem(Entry);
        return Item ? Item->Hand : EGHHeldItem::Empty;
    }
}
