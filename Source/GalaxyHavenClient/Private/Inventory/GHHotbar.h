#pragma once

#include "Inventory/GHFieldPack.h"

namespace GH::Pack
{
    // 只引用物品类型，不持有库存、装备实例或背包格号。生命周期跟随本地星图。
    class FHotbar
    {
    public:
        static constexpr int32 Count = 10;

        FHotbar() { for (auto& Entry : Entries) Entry = EEntry::Empty; }
        static bool Accepts(EEntry Item);
        static bool Available(EEntry Item, const FGHBagLayout& Layout);
        void Initialize(const FGHBagLayout& Layout);
        bool Bind(int32 Index, EEntry Item);
        EEntry At(int32 Index) const { return Index >= 0 && Index < Count ? Entries[Index] : EEntry::Empty; }

    private:
        EEntry Entries[Count];
        bool bInitialized = false;
    };
}
