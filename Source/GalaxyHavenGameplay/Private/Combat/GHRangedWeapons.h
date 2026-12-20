#pragma once

#include "Debug/GHParamId.h"
#include "Inventory/GHBagSlots.h"

namespace GH::Pack
{
    // 目录只缓存已检查的参数编号。开火与拉弓时从所在世界读取本次动作的值。
    struct FRangedProfile
    {
        EGHParam Damage, IntervalMs, Capacity, ReloadMs;
        EGHParam RangeCm, RadiusCm, HeightCm, BackToleranceDeg;
        EGHParam Bonus, DrawMs, HoldMs, SpeedCmS, Bundle, Wood;
    };

    const FRangedProfile* FindRanged(EEntry Entry);
}
