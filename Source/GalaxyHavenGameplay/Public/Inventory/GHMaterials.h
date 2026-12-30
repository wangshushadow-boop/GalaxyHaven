#pragma once

#include "CoreMinimal.h"
#include "Settings/GHRuleDefaults.h"
#include "Shared/GHResult.h"
#include <array>

namespace GH::Inventory
{
    // 地形与建造使用前八项。普通材料由物品表分配连续下标，固定上界仅用于栈上试算和无材料哨兵。
    enum EResource : uint8 { Wood, Soil, Stone, IronOre, CopperOre, Plank, Metal, Brick, BaseResourceCount, ResourceCount = 16 };
    using FAmounts = std::array<int32, ResourceCount>;

    enum class EChange : uint8 { Success, Invalid, Stale, Insufficient, NoCapacity, NoSlot, Already, Exhausted, DeliveryBlocked };
    GALAXYHAVENGAMEPLAY_API EGHResult InventoryResult(EChange Change);
    enum class EGrant : uint8 { Materials, Delivery, Gather, Chest };

    // 最后一次库存和格位变更留给已扣料工单的成品或退料。
    inline constexpr int32 LastRegularVersion = MAX_int32 - 1;

    inline constexpr int32 DefaultLimit(int32 Index)
    {
        return Index == Wood ? Defaults::WoodLimit : Defaults::MaterialLimit;
    }

    GALAXYHAVENGAMEPLAY_API FString MaterialSummary(TConstArrayView<int32> Amounts);
    GALAXYHAVENGAMEPLAY_API int32 MaterialCount();
    GALAXYHAVENGAMEPLAY_API uint8 MaterialIndex(const FString& Key);
    GALAXYHAVENGAMEPLAY_API const TCHAR* MaterialName(int32 Index);
}
