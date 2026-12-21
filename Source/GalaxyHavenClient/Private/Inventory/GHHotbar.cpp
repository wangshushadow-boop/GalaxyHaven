#include "Inventory/GHHotbar.h"
#include "Building/GHBuildText.h"

namespace GH::Pack
{
    static bool ValidShape(EEntry Item, const FGHPartSpec& Spec)
    {
        return MaterialForEntry(Item) && EntryForModule(Spec.Material) == Item &&
            Spec.Finish < 2 && Building::Module::Find(Spec.Shape);
    }

    static int64 Quantity(const FGHBagLayout& Layout, EEntry Item)
    {
        int64 Stock = 0;
        for (const FGHBagSlot& Slot : Layout.Slots)
            if (Slot.Item() == Item) Stock += Slot.Count;
        return Stock;
    }

    FText ModulePrice(const FGHPartSpec& Spec, int32 Pieces, const FGHBagLayout* Layout)
    {
        Inventory::FAmounts Recipe{};
        Building::Module::GetIngredients(Spec,Recipe);
        FString Price;
        int64 Available = MAX_int64;
        for (int32 I = 0; I < Inventory::ResourceCount; ++I)
        {
            if (Recipe[I] <= 0) continue;
            const int64 Required = int64(Recipe[I]) * Pieces;
            if (!Price.IsEmpty()) Price += TEXT(" + ");
            Price += FString::Printf(TEXT("%s × %lld"),Building::BuildText::Ingredient(I),Required);
            if (Layout)
            {
                const auto Have = Quantity(*Layout,MaterialEntries[I]);
                Available = FMath::Min(Available,Have / Recipe[I]);
                if (Have < Required) Price += Building::BuildText::English() ?
                    FString::Printf(TEXT(" (need %lld more)"),Required-Have) : FString::Printf(TEXT("（缺 %lld）"),Required-Have);
            }
        }
        if (Available != MAX_int64) Price += Building::BuildText::English() ?
            FString::Printf(TEXT("  ·  %lld available"),Available) : FString::Printf(TEXT("  ·  可放 %lld 件"),Available);
        return FText::FromString(Price);
    }

    FText FBinding::Name() const
    {
        if (const auto* Def = Building::Module::Find(Spec.Shape))
            return FText::Format(INVTEXT("{0} · {1} {2}"), Building::BuildText::Material(Spec.Material), Building::BuildText::Shape(*Def),
                Spec.Finish ? Building::BuildText::Label(TEXT("饰面"),TEXT("Polished")) : FText::GetEmpty());
        return Item == EEntry::Empty ? FText::GetEmpty() : Label(Item);
    }

    bool FBinding::Usable(const FGHBagLayout& Layout) const
    {
        if (IsDesign()) return false; // 组合另查私人库
        if (!FHotbar::Available(Item,Layout)) return false;
        if (Spec == FGHPartSpec{}) return true;
        if (!ValidShape(Item,Spec)) return false;
        Inventory::FAmounts Recipe{};
        Building::Module::GetIngredients(Spec,Recipe);
        for (int32 I = 0; I < Inventory::ResourceCount; ++I)
            if (Recipe[I] > 0 && Quantity(Layout,MaterialEntries[I]) < Recipe[I]) return false;
        return true;
    }

    FBinding FHotbar::Selection(EEntry Item) const
    {
        FBinding Choice;
        Choice.Item = Item;
        Choice.Spec = Shapes.FindRef(Item);
        if (Choice.Spec.Shape == EGHShape::None && MaterialForEntry(Item) > 4)
        {
            Choice.Spec.Material = MaterialForEntry(Item);
            Choice.Spec.Shape = EGHShape::Tile1;
        }
        return Choice;
    }

    bool FHotbar::Choose(EEntry Item, FGHPartSpec Spec)
    {
        if (!MaterialForEntry(Item)) return false;
        if (Spec == FGHPartSpec{} && MaterialForEntry(Item) <= 4) Shapes.Remove(Item);
        else if (ValidShape(Item,Spec)) Shapes.Add(Item,Spec);
        else return false;
        return true;
    }

    bool FHotbar::Accepts(EEntry Item)
    {
        if (Item == EEntry::Dig) return false;
        return IsHandItem(Item) || PartFor(Item).IsSet() || MaterialForEntry(Item) ||
            (Item > EEntry::Dismantle && Item <= EEntry::Block);
    }

    bool FHotbar::Available(EEntry Item, const FGHBagLayout& Layout)
    {
        return Accepts(Item) && (CatalogTemplate(Item) || Layout.Has(Item));
    }

    void FHotbar::Initialize(const FGHBagLayout& Layout)
    {
        if (bInitialized || Layout.Slots.Num() != Total) return;
        constexpr EEntry Defaults[] = { EEntry::Empty, EEntry::Gun, EEntry::Foundation, EEntry::Wall,
            EEntry::Fill, EEntry::Post, EEntry::Tunnel, EEntry::Cut };
        for (int32 I = 0; I < UE_ARRAY_COUNT(Defaults); ++I)
            if (Available(Defaults[I], Layout)) Entries[I].Item = Defaults[I];
        bInitialized = true;
    }

    bool FHotbar::Bind(int32 Index, const FBinding& Choice)
    {
        if (!bInitialized || Index < 0 || Index >= Count) return false;
        if (Choice.IsDesign())
        {
            if (Choice.Item != EEntry::Empty || Choice.Revision <= 0 || Choice.Spec != FGHPartSpec{}) return false;
        }
        else if (!Accepts(Choice.Item) || Choice.Revision || Choice.Digest ||
            (Choice.Spec == FGHPartSpec{} && MaterialForEntry(Choice.Item) > 4) ||
            (Choice.Spec != FGHPartSpec{} && !ValidShape(Choice.Item,Choice.Spec))) return false;
        if (Entries[Index] == Choice) return true;
        for (FBinding& Previous : Entries)
            if (Previous == Choice) Previous = {};
        Entries[Index] = Choice;
        return true;
    }
}
