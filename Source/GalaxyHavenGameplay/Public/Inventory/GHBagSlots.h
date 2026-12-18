#pragma once

#include "Inventory/GHMaterials.h"
#include "GHBagSlots.generated.h"

namespace GH::Pack
{
    enum class EEntry : uint8
    {
        Wood, Soil, Stone, Iron, Copper,
        Foundation, Wall, Post, Beam, Roof,
        Dismantle, Cut, Patch, Grid, Blast,
        Winch, Block, Dig, Fill, Tunnel, Gun, Empty,
        Chest, Helmet, Armor, Gloves, Guards, Pendant, Pack, Shield, Boots
    };
    static_assert(uint8(EEntry::Foundation) == Inventory::ResourceCount);
    inline constexpr int32 Cells = 30;
    inline constexpr int32 Wearables = int32(EEntry::Boots) - int32(EEntry::Helmet) + 1;
    inline constexpr int32 Total = Cells + Wearables;

    inline bool CanDrop(EEntry Item)
    {
        return Item < EEntry::Foundation || (Item >= EEntry::Dig && Item <= EEntry::Gun) ||
            (Item >= EEntry::Helmet && Item <= EEntry::Boots);
    }

    inline int32 WearSlot(EEntry Entry)
    {
        return Entry >= EEntry::Helmet ? Cells + int32(Entry) - int32(EEntry::Helmet) : INDEX_NONE;
    }
}

USTRUCT()
struct FGHBagSlot
{
    GENERATED_BODY()

    UPROPERTY()
    uint8 Type = uint8(GH::Pack::EEntry::Empty);
    UPROPERTY()
    int32 Count = 0;

    FGHBagSlot() = default;
    explicit FGHBagSlot(GH::Pack::EEntry Entry, int32 Amount = 1) : Type(uint8(Entry)), Count(Amount) {}
    GH::Pack::EEntry Item() const { return GH::Pack::EEntry(Type); }
};

// 前 30 格为自由背包，末尾 8 格只能接收对应部位。金额和施工版本仍由材料快照维护。
USTRUCT()
struct GALAXYHAVENGAMEPLAY_API FGHBagLayout
{
    GENERATED_BODY()

    UPROPERTY()
    TArray<FGHBagSlot> Slots;
    UPROPERTY()
    int32 Version = 0;

    void Initialize(const TArray<int32>& Totals);
    void Reconcile(const TArray<int32>& Totals);
    bool Move(int32 From, int32 To, int32 Amount, int32 ExpectedVersion);
    bool Sort(int32 ExpectedVersion);
    uint8 Worn() const;
    int32 FreeSlot() const;
    bool Has(GH::Pack::EEntry Entry) const
    {
        return Slots.ContainsByPredicate([Entry](const FGHBagSlot& Slot){return Slot.Count && Slot.Item() == Entry;});
    }
};
