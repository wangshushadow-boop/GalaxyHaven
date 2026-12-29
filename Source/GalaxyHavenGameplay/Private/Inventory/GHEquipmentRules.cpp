#include "Inventory/GHEquipmentRules.h"
#include "Inventory/GHItemCatalog.h"
#include <cstddef>
#include <cstdint>
#include <gametools/equipment/loadout.hpp>

namespace GH::Equipment
{
    using namespace GH::Pack;

    static int32 PackBonus(const FGHBagSlot& Cell)
    {
        const auto* Item = Cell.Count == 1 ? FindItem(Cell.Item()) : nullptr;
        return Item ? Item->ExtraSlots : 0;
    }

    int32 BonusSlots(TConstArrayView<FGHBagSlot> Slots)
    {
        return Slots.IsValidIndex(BackSlot) ? PackBonus(Slots[BackSlot]) : 0;
    }

    TOptional<int32> CapacityAfterChange(TConstArrayView<FGHBagSlot> Slots, int32 From, int32 To)
    {
        using namespace gametools::equipment;
        const bool bEquip = IsWearSlot(To);
        if (!ItemCatalogVersion() || Slots.Num() != Total || !Slots.IsValidIndex(From) || !Slots.IsValidIndex(To) ||
            Slots[From].Count != 1 || bEquip == IsWearSlot(From)) return {};
        if (bEquip ? WearSlot(Slots[From].Item()) != To : Slots[To].Count != 0) return {};
        Item Equipped[Wearables];
        std::size_t Count = 0;
        for (int32 I = 0; I < Wearables; ++I)
        {
            const auto& Cell = Slots[Cells + I];
            if (!Cell.Count) continue;
            if (Cell.Count != 1 || WearSlot(Cell.Item()) != Cells + I) return {};
            Equipped[Count++] = {Cell.InstanceId, uint64(1) << I};
        }
        const Request Change{bEquip ? gametools::equipment::Action::Equip : gametools::equipment::Action::Unequip,
            {Slots[From].InstanceId, bEquip ? uint64(1) << (To - Cells) : 0}};
        std::uint64_t Removed[1]{};
        const auto Plan = plan_change({Equipped, Count}, (1u << Wearables) - 1, Change, Removed);
        const int32 WornSlot = bEquip ? To : From;
        const auto& Previous = Slots[WornSlot];
        if (Plan.status != Status::Success || Plan.count != std::size_t(Previous.Count) ||
            Removed[0] != Previous.InstanceId) return {};
        if (WornSlot != BackSlot) return Cells + BonusSlots(Slots);
        return Cells + (bEquip ? PackBonus(Slots[From]) : 0);
    }
}
