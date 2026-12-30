#pragma once

#include "Inventory/GHItemTypes.h"
#include "Inventory/GHMaterials.h"

namespace GH::Pack
{
    // Entry 是背包、掉落和手持同步的稳定编号。Hand 仅描述复用的行为。
    struct FItemDefinition
    {
        EEntry Entry = EEntry::Empty;
        FString Key;
        FString Label;
        EWearSlot Slot = EWearSlot::None;
        bool bStackable = false;
        int32 ExtraSlots = 0;
        uint8 Material = Inventory::ResourceCount;
        EGHHeldItem Hand = EGHHeldItem::Empty;
        EGHFirearmStyle GunStyle = EGHFirearmStyle::None;
        bool bHeavyHit = false;
        FName Attack;
        FName Visual;
        bool bStarter = false;

        bool IsWearable() const { return Slot < EWearSlot::Count; }
        bool IsVariant() const
        {
            return (Entry > EEntry::Brick && Entry < EEntry::Sword) ||
                (int32(Entry) >= 128 && int32(Entry) <= LastVariantId);
        }
    };

    // 进程启动后只读。版本同时覆盖物品规则、攻击和外观，0 表示配置无效。
    GALAXYHAVENGAMEPLAY_API const FItemDefinition* FindItem(EEntry Entry);
    GALAXYHAVENGAMEPLAY_API const FItemDefinition* FindItem(const FString& Key);
    GALAXYHAVENGAMEPLAY_API int32 ItemCatalogVersion();
    // 只覆盖按下标持久化的材料和弹匣，价格、文案、技能和外观变化不影响读档。
    GALAXYHAVENGAMEPLAY_API int32 ItemIndexVersion();

    inline EGHHeldItem HandItem(EEntry Entry)
    {
        if (Entry == EEntry::Empty) return EGHHeldItem::Empty;
        const auto* Item = FindItem(Entry);
        return Item ? Item->Hand : EGHHeldItem::Empty;
    }

    // 材料结算使用连续索引，背包按物品表编号存放。
    GALAXYHAVENGAMEPLAY_API TConstArrayView<EEntry> MaterialEntries();
    GALAXYHAVENGAMEPLAY_API Inventory::EResource MaterialIndex(EEntry Item);

    GALAXYHAVENGAMEPLAY_API bool IsHandItem(EEntry Item);
    void ForEachStarter(TFunctionRef<void(const FItemDefinition&)> Visit);
}
