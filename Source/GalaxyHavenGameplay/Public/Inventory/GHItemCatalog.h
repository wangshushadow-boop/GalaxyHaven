#pragma once

#include "Inventory/GHBagSlots.h"
#include "Planet/GHEquipment.h"
#include "GHItemCatalog.generated.h"

UCLASS(Config=Game)
class UGHItemSettings final : public UObject
{
    GENERATED_BODY()
public:
    UPROPERTY(Config) TArray<FString> Entries;
};

namespace GH::Pack
{
    inline constexpr int32 FirstToolSlot = 6;
    inline constexpr int32 FirstBuildSlot = FirstToolSlot + int32(EGHHeldItem::Bow);

    // Entry 是背包、掉落和手持同步的稳定编号。Hand 仅描述复用的行为。
    struct FItemDefinition
    {
        EEntry Entry = EEntry::Empty;
        FString Label;
        int32 Slot = INDEX_NONE;
        EGHHeldItem Hand = EGHHeldItem::Empty;
        FName Attack;
        FName Visual;
        bool bStarter = false;
    };

    // 进程启动后只读。版本同时覆盖物品、攻击和外观，0 表示配置无效。
    GALAXYHAVENGAMEPLAY_API const FItemDefinition* FindItem(EEntry Entry);
    GALAXYHAVENGAMEPLAY_API int32 ItemCatalogVersion();

    struct FItemCatalog
    {
        TMap<EEntry, FItemDefinition> Items;
        int32 Version = 0;
    };
    FString BuildItemCatalog(TConstArrayView<FString> Rows, FItemCatalog& Out);
    void InitializeEquipment(FGHBagLayout& Bag);
}
