#pragma once

#include "CoreMinimal.h"
#include "GHItemTypes.generated.h"

// 角色随身携带的常用装备。建造是单独的临时模式，进入时收起手持物。
UENUM()
enum class EGHHeldItem : uint8 { Empty, Shovel, Drill, BlockGun, Sword, Bow, Firearm };

// 多个物品可复用同一套持握、模型和动画。弹匣与攻击参数仍按物品独立。
UENUM()
enum class EGHFirearmStyle : uint8 { None, Rifle, Pistol, LongPistol, Count UMETA(Hidden) };

namespace GH::Pack
{
    enum class EEntry : uint8
    {
        Wood, Soil, Stone, Iron, Copper,
        Stock, Assembly, Trim, Blast = 14,
        Winch, Fill = 18, Tunnel, Gun, Empty,
        Chest, Helmet, Armor, Gloves, Guards, Pendant, Pack, Shield, Boots,
        Plank, Metal, Brick,
        Sword = 40, Bow
    };
    // 存量编号也是配置表主键。34 至 39、128 至 191 由物品目录解析。
    static_assert(uint8(EEntry::Tunnel) == 19 && uint8(EEntry::Helmet) == 23 &&
        uint8(EEntry::Brick) == 33 && uint8(EEntry::Sword) == 40 && uint8(EEntry::Bow) == 41);

    // 装备只声明占用的部位。背包布局负责将部位映射到网络格号。
    enum class EWearSlot : uint8 { Helmet, Armor, Gloves, Guards, Pendant, Pack, Shield, Boots, Count, None = 255 };
    inline constexpr int32 Wearables = int32(EWearSlot::Count);
    static_assert(Wearables == int32(EEntry::Boots) - int32(EEntry::Helmet) + 1);

    inline constexpr int32 LastVariantId = 191;
    inline constexpr int32 MaxBonusCells = 16;
    // 初始库存为每种材料和每件随身变体各预留一格。
    inline constexpr int32 MaxStarterStacks = 24;
}
