#pragma once

#include "Inventory/GHItemCatalog.h"
#include "Inventory/GHItemTypes.h"
#include "Inventory/GHMaterials.h"
#include "GHBagSlots.generated.h"

namespace GH::Pack
{
    // 前六格预留给材料，手持行为从 1 起算，按行为编号放入默认格。
    inline constexpr int32 HandSlotBase = 6;
    inline constexpr int32 FirstBuildSlot = HandSlotBase + int32(EGHHeldItem::Bow) + 1;
    inline constexpr int32 Cells = 33;
    inline constexpr int32 BackSlot = Cells + int32(EWearSlot::Pack);
    inline constexpr int32 Total = Cells + Wearables + MaxBonusCells;

    // 背包序号与传输用的数组下标在这里转换，穿戴位紧随基础格。
    inline int32 BagSlot(int32 Ordinal) { return Ordinal < Cells ? Ordinal : Ordinal + Wearables; }
    inline bool IsWearSlot(int32 Index) { return Index >= Cells && Index < Cells + Wearables; }

    inline constexpr int32 WearSlot(EWearSlot Slot) { return Slot < EWearSlot::Count ? Cells + int32(Slot) : INDEX_NONE; }
    GALAXYHAVENGAMEPLAY_API int32 WearSlot(EEntry Entry);

    inline bool CanDrop(EEntry Item, bool bDiscard = false)
    {
        return MaterialIndex(Item) != Inventory::ResourceCount ||
            (!bDiscard && (IsHandItem(Item) || WearSlot(Item) != INDEX_NONE));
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

// 穿戴位与扩展格各自保留固定下标。可用容量由当前穿戴定义决定。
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
    // 恢复时按当前装备容量收回越界堆栈。无法无损收回时保留原档。
    bool RestoreCapacity();
    bool ValidSlots() const;
    // 只统计当前可用背包格。未同步或数量损坏的布局不能参与结算。
    TOptional<GH::Inventory::FAmounts> Materials() const;
    // 同一笔材料结算和装备产出共用候选格位，失败时保留原布局和实例序号。
    GH::Inventory::EChange Reconcile(const GH::Inventory::FAmounts& Totals,
        GH::Pack::EEntry Product = GH::Pack::EEntry::Empty);
    GH::Inventory::EChange Move(int32 From, int32 To, int32 Amount, int32 ExpectedVersion);
    GH::Inventory::EChange Sort(int32 ExpectedVersion);
    uint8 Worn() const;
    int32 BonusSlots() const;
    int32 Capacity() const { return GH::Pack::Cells + BonusSlots(); }
    bool IsBagSlot(int32 Index) const;
    bool CanDropSlot(int32 Index, GH::Pack::EEntry Held, bool bDiscard = false) const
    {
        return IsBagSlot(Index) && Slots[Index].Item() != Held && GH::Pack::CanDrop(Slots[Index].Item(), bDiscard);
    }
    int32 FreeSlot() const;
    int32 EquipmentSource(GH::Pack::EEntry Item) const;
    bool Has(GH::Pack::EEntry Entry) const
    {
        return Slots.ContainsByPredicate([Entry](const FGHBagSlot& Slot){return Slot.Count && Slot.Item() == Entry;});
    }
private:
    friend class UGHInventoryComponent;
    // 目标为空指针时直接清除，不分配新实例。
    GH::Inventory::EChange MoveStack(int32 From, FGHBagSlot* To, int32 Amount);
};
