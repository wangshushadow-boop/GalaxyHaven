#pragma once

#include "Inventory/GHFieldPack.h"
#include "Building/GHPartShape.h"

namespace GH::Pack
{
    // 快捷格只持有可复核的选择。叠放数量、场景身份与设计内容均由各自的数据源管理。
    struct FBinding
    {
        EEntry Item = EEntry::Empty;
        FGHPartSpec Spec;
        FGuid Design;
        int32 Revision = 0;
        uint32 Digest = 0;

        bool operator==(const FBinding&) const = default;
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
        FText Name() const;
        bool Usable(const FGHBagLayout& Layout) const;
    };

    class FHotbar
    {
    public:
        static constexpr int32 Count = 10;
        static bool Accepts(EEntry Item);
        static bool Available(EEntry Item, const FGHBagLayout& Layout);
        void Initialize(const FGHBagLayout& Layout);
        bool Bind(int32 Index, const FBinding& Choice);
        bool Bind(int32 Index, EEntry Item) { return Bind(Index,Selection(Item)); }
        FBinding Get(int32 Index) const { return Index >= 0 && Index < Count ? Entries[Index] : FBinding{}; }
        EEntry At(int32 Index) const { return Get(Index).Item; }
        FBinding Selection(EEntry Item) const;

    private:
        FBinding Entries[Count];
        bool bInitialized = false;
    };
}
