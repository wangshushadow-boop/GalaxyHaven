#pragma once

#include "UI/Inventory/GHFieldPack.h"
#include "Building/GHPartShape.h"

namespace GH::Building { struct FBlueprintEntry; }

namespace GH::Pack
{
    // 快捷格只持有可复核的选择。叠放数量、场景身份与设计内容均由各自的数据源管理。
    struct FBinding
    {
        EEntry Item = EEntry::Empty;
        FGHPartSpec Spec{};
        FGuid Design{};
        int32 Revision = 0;
        uint32 Digest = 0;
        int32 PresetIndex = INDEX_NONE;

        bool operator==(const FBinding&) const = default;
        bool IsAssembly() const { return Item == EEntry::Assembly; }
        bool IsPreset() const { return IsAssembly() && PresetIndex != INDEX_NONE; }
        bool IsDesign() const { return Item == EEntry::Assembly && Design.IsValid(); }
        bool IsStock() const { return Item == EEntry::Stock; }
        // Shape=None 表示按库存自动选择毛坯，绝不代表一个可提交的物理零件。
        static FBinding Stock(uint8 Material, EGHShape Shape = EGHShape::None)
        {
            FBinding Choice;
            Choice.Item = EEntry::Stock;
            Choice.Spec.Material = Material;
            Choice.Spec.Shape = Shape;
            return Choice;
        }
        static FBinding Preset(int32 Index, uint8 Material)
        {
            FBinding Choice;
            Choice.Item = EEntry::Assembly;
            Choice.PresetIndex = Index;
            Choice.Spec.Material = Material;
            return Choice;
        }
        FText Name() const;
        bool Valid() const;
        bool InBag(const FGHBagLayout& Layout) const;
    };

    enum class EBindingState { Empty, Missing, StaleDesign, Ready };

    class FHotbar
    {
    public:
        static constexpr int32 Count = 10;
        bool IsHidden() const { return bHidden; }
        void ToggleVisibility() { bHidden = !bHidden; ClearTarget(); }
        static bool Accepts(EEntry Item);
        EBindingState State(const FBinding& Choice, const FGHBagLayout& Layout) const;
        void ReloadDesigns(TConstArrayView<Building::FBlueprintEntry> Catalog, FBinding Recolored = {});
        FBinding DesignFor(FGuid Id) const;
        FText Describe(int32 Index) const;
        void Initialize(const FGHBagLayout& Layout);
        void Select(const FBinding& Choice, bool bPending = false);
        const FBinding& Selected() const { return Current; }
        bool PendingDesign() const { return bPendingDesign; }
        void CancelPending() { if (bPendingDesign) Select({}); }

        // 快捷栏内的空隙也会拦截松手，但没有可绑定的目标。
        void PointAt(int32 Index, const FBinding& Choice, const FGHBagLayout& Layout);
        void ClearTarget() { Target.Reset(); Candidate = {}; }
        bool IsTarget() const { return Target.IsSet(); }
        int32 TargetIndex() const { return Target.Get(INDEX_NONE); }
        bool CanDropHere() const { return Candidate.Item != EEntry::Empty; }
        bool BindTarget(const FBinding& Choice, const FGHBagLayout& Layout);
        bool BindSlot(int32 Index, const FBinding& Choice, const FGHBagLayout& Layout);

        uint32 Revision() const { return Serial; }
        FBinding Get(int32 Index) const { return Index >= 0 && Index < Count ? Entries[Index] : FBinding{}; }

    private:
        bool Bind(int32 Index, const FBinding& Choice);
        struct FDesignInfo { FBinding Key; FString Name; };
        TMap<FGuid,FDesignInfo> Designs;
        FBinding Entries[Count];
        bool bInitialized = false;
        bool bHidden = false;
        uint32 Serial = 0;
        FBinding Current;
        bool bPendingDesign = false;
        TOptional<int32> Target;
        FBinding Candidate;
    };
}
