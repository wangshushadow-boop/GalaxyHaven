#include "Inventory/GHHotbar.h"

namespace GH::Pack
{
    bool FHotbar::Accepts(EEntry Item)
    {
        if (Item == EEntry::Dig) return false;
        // 积木原料可以拖到场景施工，但不能作为成品构件绑定。
        return IsHandItem(Item) || PartFor(Item).IsSet() || (Item >= EEntry::Dismantle && Item <= EEntry::Block);
    }

    bool FHotbar::Available(EEntry Item, const FGHBagLayout& Layout)
    {
        return Accepts(Item) && (CatalogTemplate(Item) || Layout.Has(Item));
    }

    void FHotbar::Initialize(const FGHBagLayout& Layout)
    {
        if (bInitialized || Layout.Slots.Num() != Total) return;
        constexpr EEntry Defaults[] = { EEntry::Empty, EEntry::Gun, EEntry::Foundation, EEntry::Wall,
            EEntry::Fill, EEntry::Post, EEntry::Tunnel, EEntry::Dismantle };
        for (int32 I = 0; I < UE_ARRAY_COUNT(Defaults); ++I)
            if (Available(Defaults[I], Layout)) Entries[I] = Defaults[I];
        bInitialized = true;
    }

    bool FHotbar::Bind(int32 Index, EEntry Item)
    {
        if (!bInitialized || Index < 0 || Index >= Count || !Accepts(Item)) return false;
        if (Entries[Index] == Item) return true;
        for (EEntry& Previous : Entries)
            if (Previous == Item) Previous = EEntry::Empty;
        Entries[Index] = Item;
        return true;
    }
}
