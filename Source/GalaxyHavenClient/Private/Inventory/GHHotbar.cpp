#include "Inventory/GHHotbar.h"
#include "Building/GHBuildText.h"
#include "Inventory/GHStock.h"

namespace GH::Pack
{
    FText FBinding::Name() const
    {
        if (!IsStock()) return Item == EEntry::Empty ? FText::GetEmpty() : Label(Item);
        const auto* Definition = Building::Module::Find(Spec.Shape);
        return FText::Format(INVTEXT("{0} · {1}"),Building::BuildText::Material(Spec.Material),
            Definition ? Building::BuildText::Shape(*Definition) : Building::BuildText::Label(TEXT("自动"),TEXT("Auto")));
    }

    bool FBinding::Usable(const FGHBagLayout& Layout) const
    {
        return IsStock() || (!IsDesign() && FHotbar::Available(Item,Layout));
    }

    FBinding FHotbar::Selection(EEntry Item) const
    {
        FBinding Choice;
        Choice.Item = Item;
        return Choice;
    }

    bool FHotbar::Accepts(EEntry Item)
    {
        return (Item != EEntry::Dig && IsHandItem(Item)) || Item == EEntry::Blast || Item == EEntry::Winch;
    }

    bool FHotbar::Available(EEntry Item, const FGHBagLayout& Layout)
    {
        return Accepts(Item) && Layout.Has(Item);
    }

    void FHotbar::Initialize(const FGHBagLayout& Layout)
    {
        if (bInitialized || Layout.Slots.Num() != Total) return;
        constexpr EEntry Defaults[] = { EEntry::Empty, EEntry::Gun, EEntry::Empty, EEntry::Empty,
            EEntry::Fill, EEntry::Empty, EEntry::Tunnel };
        for (int32 I = 0; I < UE_ARRAY_COUNT(Defaults); ++I)
            if (Available(Defaults[I], Layout)) Entries[I] = Selection(Defaults[I]);
        Entries[2] = FBinding::Stock(1);
        Entries[3] = FBinding::Stock(2);
        bInitialized = true;
    }

    bool FHotbar::Bind(int32 Index, const FBinding& Choice)
    {
        if (!bInitialized || Index < 0 || Index >= Count) return false;
        if (Choice.IsDesign())
        {
            if (Choice.Revision <= 0 || Choice.Spec != FGHPartSpec{}) return false;
        }
        else if (Choice.IsStock())
        {
            const auto& Spec = Choice.Spec;
            if (!Spec.Material || Spec.Material > Stock::MaterialCount ||
                (Spec.Shape != EGHShape::None && !Building::Module::Find(Spec.Shape)) ||
                Choice != FBinding::Stock(Spec.Material,Spec.Shape)) return false;
        }
        else if (!Accepts(Choice.Item) || Choice != Selection(Choice.Item)) return false;
        if (Entries[Index] == Choice) return true;
        for (FBinding& Previous : Entries)
            if (Previous == Choice) Previous = {};
        Entries[Index] = Choice;
        return true;
    }
}
