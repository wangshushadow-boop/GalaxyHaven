#pragma once

#include "Combat/GHArrowEffect.h"
#include "Debug/GHParamId.h"
#include "Inventory/GHItemTypes.h"

namespace GH::Pack
{
    // 目录只缓存已检查的参数编号。开火与拉弓时从所在世界读取本次动作的值。
    struct FRangedProfile
    {
        EGHParam Damage, IntervalMs, Capacity, ReloadMs;
        EGHParam RangeCm, RadiusCm, HeightCm, BackToleranceDeg;
        EGHParam Bonus, DrawMs, HoldMs, SpeedCmS, Bundle, Wood;
        EGHParam ArrowEffect, PoisonPower, PoisonDurationMs, PoisonIntervalMs, PoisonMaxStacks;
        EGHParam FirePower, FireDurationMs, FireIntervalMs;

        FGHArrowEffect ReadEffect(FGHArrowEffect::EKind Kind, TFunctionRef<double(EGHParam)> Read) const;
        FString ValidateEffects(TFunctionRef<double(EGHParam)> Read) const;
    };

    const FRangedProfile* FindRanged(EEntry Entry);
}
