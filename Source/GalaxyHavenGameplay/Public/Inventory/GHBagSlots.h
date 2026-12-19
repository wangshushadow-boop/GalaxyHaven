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
        Chest, Helmet, Armor, Gloves, Guards, Pendant, Pack, Shield, Boots,
        Plank, Metal, Brick, SurveyPack,
        Deck, StairDeck, Stairs, Fence, Decor, Sword, Bow
    };
    // 快照按材料索引排列，物品编号保持兼容原来的建造、手持和穿戴条目。
    inline constexpr EEntry MaterialEntries[] = {
        EEntry::Wood, EEntry::Soil, EEntry::Stone, EEntry::Iron, EEntry::Copper,
        EEntry::Plank, EEntry::Metal, EEntry::Brick
    };
    static_assert(UE_ARRAY_COUNT(MaterialEntries) == Inventory::ResourceCount);

    inline Inventory::EResource MaterialIndex(EEntry Item)
    {
        for (uint8 I = 0; I < Inventory::ResourceCount; ++I)
            if (MaterialEntries[I] == Item) return Inventory::EResource(I);
        return Inventory::ResourceCount;
    }

    inline constexpr int32 Cells = 30;
    inline constexpr int32 Wearables = int32(EEntry::Boots) - int32(EEntry::Helmet) + 1;
    inline constexpr int32 BonusCells = 2;
    inline constexpr int32 Total = Cells + Wearables + BonusCells;

    // 背包序号与传输用的数组下标在这里转换，穿戴位始终为 30…37。
    inline int32 BagSlot(int32 Ordinal) { return Ordinal < Cells ? Ordinal : Ordinal + Wearables; }
    inline bool IsWearSlot(int32 Index) { return Index >= Cells && Index < Cells + Wearables; }

    inline int32 WearSlot(EEntry Entry)
    {
        if (Entry == EEntry::SurveyPack) Entry = EEntry::Pack;
        return Entry >= EEntry::Helmet && Entry <= EEntry::Boots ?
            Cells + int32(Entry) - int32(EEntry::Helmet) : INDEX_NONE;
    }

    inline bool IsHandItem(EEntry Item)
    {
        return (Item >= EEntry::Dig && Item <= EEntry::Gun) || Item == EEntry::Sword || Item == EEntry::Bow;
    }

    inline bool CanDrop(EEntry Item)
    {
        return MaterialIndex(Item) != Inventory::ResourceCount || IsHandItem(Item) ||
            WearSlot(Item) != INDEX_NONE;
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
    UPROPERTY()
    uint64 InstanceId = 0;

    FGHBagSlot() = default;
    explicit FGHBagSlot(GH::Pack::EEntry Entry, int32 Amount = 1, uint64 Id = 0)
        : Type(uint8(Entry)), Count(Amount), InstanceId(Id) {}
    GH::Pack::EEntry Item() const { return GH::Pack::EEntry(Type); }
};

// 穿戴位与扩展格各自保留固定下标。扩展格只有穿上勘探背包后才可用。
USTRUCT()
struct GALAXYHAVENGAMEPLAY_API FGHBagLayout
{
    GENERATED_BODY()

    UPROPERTY()
    TArray<FGHBagSlot> Slots;
    UPROPERTY()
    int32 Version = 0;
    UPROPERTY()
    uint64 NextInstance = 1;

    void Initialize(const TArray<int32>& Totals);
    bool Reconcile(const TArray<int32>& Totals, bool bMergeStacks = true);
    bool Move(int32 From, int32 To, int32 Amount, int32 ExpectedVersion);
    bool Sort(int32 ExpectedVersion);
    uint8 Worn() const;
    bool SurveyEquipped() const;
    int32 Capacity() const;
    bool IsBagSlot(int32 Index) const;
    int32 FreeSlot() const;
    bool Has(GH::Pack::EEntry Entry) const
    {
        return Slots.ContainsByPredicate([Entry](const FGHBagSlot& Slot){return Slot.Count && Slot.Item() == Entry;});
    }
};
