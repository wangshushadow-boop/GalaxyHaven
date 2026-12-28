#include "UI/Inventory/GHHotbar.h"
#include "UI/Building/GHBuildText.h"
#include "Building/GHBuildPresets.h"
#include "Inventory/GHStock.h"
#include "Building/GHBlueprintLibrary.h"

namespace GH::Pack
{
    FText FBinding::Name() const
    {
        if (IsPreset()) return FText::Format(INVTEXT("{0} · {1}"),
            Building::BuildText::Material(Spec.Material), Building::BuildPresets::Name(PresetIndex));
        if (!IsStock()) return Item == EEntry::Empty ? FText::GetEmpty() : Label(Item);
        const auto* Definition = Building::Module::Find(Spec.Shape);
        return FText::Format(INVTEXT("{0} · {1}"),Building::BuildText::Material(Spec.Material),
            Definition ? Building::BuildText::Shape(*Definition) : Building::BuildText::Label(TEXT("自动"),TEXT("Auto")));
    }

    bool FBinding::Valid() const
    {
        if (IsPreset())
            return PresetIndex >= 0 && PresetIndex < Building::BuildPresets::Count &&
                GH::Stock::ValidMaterial(Spec.Material) && *this == Preset(PresetIndex,Spec.Material);
        if (IsDesign()) return Revision > 0 && Spec == FGHPartSpec{};
        if (IsStock())
            return GH::Stock::ValidMaterial(Spec.Material) &&
                (Spec.Shape == EGHShape::None || Building::Module::Find(Spec.Shape)) &&
                *this == Stock(Spec.Material, Spec.Shape);
        return FHotbar::Accepts(Item) && *this == FBinding{Item};
    }

    FBinding FHotbar::DesignFor(FGuid Id) const
    {
        const auto* Info = Designs.Find(Id);
        return Info ? Info->Key : FBinding{};
    }

    void FHotbar::ReloadDesigns(TConstArrayView<Building::FBlueprintEntry> Catalog, FBinding Recolored)
    {
        ++Serial;
        Designs.Reset();
        for (const auto& Entry : Catalog)
        {
            auto& Info = Designs.Add(Entry.Id);
            Info.Name = Entry.Name;
            auto& Key = Info.Key;
            Key.Item = EEntry::Assembly;
            Key.Design = Entry.Id;
            Key.Revision = Entry.Revision;
            Key.Digest = Entry.Digest;
            // 仅本次换材质的原版本跟随更新，其他失效引用仍须手动重新绑定。
            if (Recolored.IsDesign() && Recolored.Design == Key.Design)
                for (int32 I=0; I<FHotbar::Count; ++I)
                    if (Get(I) == Recolored) Bind(I,Key);
        }
    }

    FText FHotbar::Describe(int32 Index) const
    {
        const auto Choice = Get(Index);
        if (!Choice.IsDesign()) return Choice.Name();
        const auto* Info = Designs.Find(Choice.Design);
        return Info && Info->Key == Choice ? FText::FromString(Info->Name) :
            INVTEXT("设计已失效，请重新绑定");
    }

    bool FHotbar::Accepts(EEntry Item)
    {
        return IsHandItem(Item) || Item == EEntry::Blast || Item == EEntry::Winch;
    }

    bool FBinding::InBag(const FGHBagLayout& Layout) const
    {
        return !IsStock() && !IsAssembly() && Valid() && Layout.Has(Item);
    }

    EBindingState FHotbar::State(const FBinding& Choice, const FGHBagLayout& Layout) const
    {
        if (Choice.Item == EEntry::Empty) return EBindingState::Empty;
        if (!bInitialized || LayoutVersion(Layout) == INDEX_NONE) return EBindingState::Missing;
        if (Choice.IsDesign())
            return Choice.Valid() && DesignFor(Choice.Design) == Choice ? EBindingState::Ready : EBindingState::StaleDesign;
        // 方材只选择规格，缺料提示由落点预览给出。普通物品要核对最新库存。
        const bool bAvailable = (Choice.IsStock() || Choice.IsPreset()) ? Choice.Valid() : Choice.InBag(Layout);
        return bAvailable ? EBindingState::Ready : EBindingState::Missing;
    }

    void FHotbar::Initialize(const FGHBagLayout& Layout)
    {
        if (bInitialized || LayoutVersion(Layout) == INDEX_NONE) return;
        bInitialized = true;
        ++Serial;
        constexpr EEntry Defaults[] = { EEntry::Empty, EEntry::Gun, EEntry::Empty, EEntry::Empty,
            EEntry::Fill, EEntry::Empty, EEntry::Tunnel };
        for (int32 I = 0; I < UE_ARRAY_COUNT(Defaults); ++I)
        {
            const FBinding Choice{Defaults[I]};
            if (State(Choice, Layout) == EBindingState::Ready) Entries[I] = Choice;
        }
        Entries[2] = FBinding::Stock(1);
        Entries[3] = FBinding::Stock(2);
    }

    void FHotbar::Select(const FBinding& Choice, bool bPending)
    {
        Current = Choice;
        bPendingDesign = bPending && Choice.IsAssembly();
    }

    void FHotbar::PointAt(int32 Index, const FBinding& Choice, const FGHBagLayout& Layout)
    {
        Target = Index;
        Candidate = Index >= 0 && Index < Count && State(Choice, Layout) == EBindingState::Ready ? Choice : FBinding{};
    }

    bool FHotbar::BindTarget(const FBinding& Choice, const FGHBagLayout& Layout)
    {
        return CanDropHere() && Candidate == Choice && BindSlot(TargetIndex(), Choice, Layout);
    }

    bool FHotbar::BindSlot(int32 Index, const FBinding& Choice, const FGHBagLayout& Layout)
    {
        return State(Choice, Layout) == EBindingState::Ready && Bind(Index, Choice);
    }

    bool FHotbar::Bind(int32 Index, const FBinding& Choice)
    {
        if (!bInitialized || Index < 0 || Index >= Count || !Choice.Valid()) return false;
        if (Entries[Index] == Choice) return true;
        for (FBinding& Previous : Entries)
            if (Previous == Choice) Previous = {};
        Entries[Index] = Choice;
        ++Serial;
        return true;
    }
}
