#pragma once

#include "CoreMinimal.h"
#include "Settings/GHRuleDefaults.h"
#include "Shared/GHResult.h"
#include <array>

namespace GH::Inventory
{
    // 索引同时用于库存快照与回填增量。新增材料时在末尾追加。
    enum EResource : uint8 { Wood, Soil, Stone, IronOre, CopperOre, Plank, Metal, Brick, ResourceCount };
    using FAmounts = std::array<int32, ResourceCount>;

    enum class EChange : uint8 { Success, Invalid, Stale, Insufficient, NoCapacity, NoSlot, Already, Exhausted };
    GALAXYHAVENGAMEPLAY_API EGHResult InventoryResult(EChange Change);
    enum class EGrant : uint8 { Materials, SurveyPack, Delivery };

    // 最后一次库存和格位变更留给已扣料工单的成品或退料。
    inline constexpr int32 LastRegularVersion = MAX_int32 - 1;

    struct FResource
    {
        const TCHAR* Name;
        int32 Capacity = Defaults::MaterialLimit;
    };

    inline constexpr FResource Resources[] = {
        {TEXT("木材"), Defaults::WoodLimit},
        {TEXT("泥土")},
        {TEXT("石材")},
        {TEXT("铁矿")},
        {TEXT("铜矿")},
        {TEXT("木板")},
        {TEXT("金属")},
        {TEXT("砖块")}
    };
    static_assert(UE_ARRAY_COUNT(Resources) == ResourceCount);

    // 交易、配方和掉落使用相同的配置名，未知材料不能作为库存下标。
    inline uint8 MaterialIndex(const FString& Name)
    {
        static constexpr const TCHAR* Keys[] = {
            TEXT("Wood"), TEXT("Soil"), TEXT("Stone"), TEXT("IronOre"), TEXT("CopperOre"),
            TEXT("Plank"), TEXT("Metal"), TEXT("Brick")
        };
        static_assert(UE_ARRAY_COUNT(Keys) == ResourceCount);
        for (uint8 I = 0; I < ResourceCount; ++I)
            if (Name.Equals(Keys[I], ESearchCase::CaseSensitive)) return I;
        return ResourceCount;
    }

    GALAXYHAVENGAMEPLAY_API const TCHAR* MaterialName(int32 Index);
}
