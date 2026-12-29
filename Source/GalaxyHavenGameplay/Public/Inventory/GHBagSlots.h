#pragma once

#include "Inventory/GHMaterials.h"
#include "GHBagSlots.generated.h"

namespace GH::Pack
{
    enum class EEntry : uint8
    {
        Wood, Soil, Stone, Iron, Copper,
        Stock, Assembly, Trim, Blast = 14,
        Winch, Fill = 18, Tunnel, Gun, Empty,
        Chest, Helmet, Armor, Gloves, Guards, Pendant, Pack, Shield, Boots,
        Plank, Metal, Brick, SurveyPack,
        Sword = 40, Bow,
        Rifle = 142, Pistol, LongPistol
    };
    // 存量编号也是配置表主键。128 至 191 留作同类装备变体，不占用建造编号。
    static_assert(uint8(EEntry::Tunnel) == 19 && uint8(EEntry::Helmet) == 23 &&
        uint8(EEntry::SurveyPack) == 34 && uint8(EEntry::Sword) == 40 && uint8(EEntry::Bow) == 41);
    // 材料结算使用连续索引，背包按物品表编号存放。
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

    inline constexpr int32 Cells = 33;
    inline constexpr int32 Wearables = int32(EEntry::Boots) - int32(EEntry::Helmet) + 1;
    inline constexpr int32 BonusCells = 2;
    inline constexpr int32 Total = Cells + Wearables + BonusCells;

    // 背包序号与传输用的数组下标在这里转换，穿戴位紧随基础格。
    inline int32 BagSlot(int32 Ordinal) { return Ordinal < Cells ? Ordinal : Ordinal + Wearables; }
    inline bool IsWearSlot(int32 Index) { return Index >= Cells && Index < Cells + Wearables; }

    GALAXYHAVENGAMEPLAY_API int32 WearSlot(EEntry Entry);
    GALAXYHAVENGAMEPLAY_API bool IsHandItem(EEntry Item);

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
    bool operator==(const FGHBagSlot&) const = default;
    GH::Pack::EEntry Item() const { return GH::Pack::EEntry(Type); }
    GALAXYHAVENGAMEPLAY_API int32 SelectQuantity(int64 Requested, int32 Reserve = 0) const;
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

    void Initialize(const GH::Inventory::FAmounts& Totals);
    // 只统计当前可用背包格。未同步或数量损坏的布局不能参与结算。
    TOptional<GH::Inventory::FAmounts> Materials() const;
    // 同一笔材料结算和装备产出共用候选格位，失败时保留原布局和实例序号。
    GH::Inventory::EChange Reconcile(const GH::Inventory::FAmounts& Totals, bool bCraftSurveyPack = false);
    GH::Inventory::EChange Move(int32 From, int32 To, int32 Amount, int32 ExpectedVersion);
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
