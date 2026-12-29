#pragma once

#include "Inventory/GHBagSlots.h"
#include "Planet/GHEquipment.h"

namespace GH::Pack
{
    // 前六格预留给材料，手持行为从 1 起算，按行为编号放入默认格。
    inline constexpr int32 HandSlotBase = 6;
    inline constexpr int32 FirstBuildSlot = HandSlotBase + int32(EGHHeldItem::Bow) + 1;

    // Entry 是背包、掉落和手持同步的稳定编号。Hand 仅描述复用的行为。
    struct FItemDefinition
    {
        EEntry Entry = EEntry::Empty;
        FString Key;
        FString Label;
        int32 Slot = INDEX_NONE;
        bool bStackable = false;
        int32 ExtraSlots = 0;
        uint8 Material = Inventory::ResourceCount;
        EGHHeldItem Hand = EGHHeldItem::Empty;
        FName Attack;
        FName Visual;
        bool bStarter = false;
    };

    // 进程启动后只读。版本同时覆盖物品规则、攻击和外观，0 表示配置无效。
    GALAXYHAVENGAMEPLAY_API const FItemDefinition* FindItem(EEntry Entry);
    GALAXYHAVENGAMEPLAY_API const FItemDefinition* FindItem(const FString& Key);
    GALAXYHAVENGAMEPLAY_API int32 ItemCatalogVersion();

    inline EGHHeldItem HandItem(EEntry Entry)
    {
        if (Entry == EEntry::Empty) return EGHHeldItem::Empty;
        const auto* Item = FindItem(Entry);
        return Item ? Item->Hand : EGHHeldItem::Empty;
    }

    void InitializeEquipment(FGHBagLayout& Bag);
}
