#pragma once

#include "Combat/GHArrowEffect.h"
#include "Debug/GHParamId.h"
#include "Inventory/GHItemTypes.h"

class UWorld;

namespace GH::Pack
{
    // 加载时解析绑定，开火或拉弓时读取当前世界的参数。
    struct FWeaponValue
    {
        EGHParam Key = EGHParam::Invalid;
        double Constant = 0.;
        double Get(const UWorld* World) const;
    };

    struct FRangedProfile
    {
        int32 MagazineIndex = INDEX_NONE;
        bool bHeavyHit = false;
        FWeaponValue Damage, IntervalMs, Capacity, ReloadMs;
        FWeaponValue RangeCm, RadiusCm, HeightCm, BackToleranceDeg;
        EGHParam Bonus, DrawMs, HoldMs, SpeedCmS, Bundle, Wood;
        EGHParam ArrowEffect, PoisonPower, PoisonDurationMs, PoisonIntervalMs, PoisonMaxStacks;
        EGHParam FirePower, FireDurationMs, FireIntervalMs;

        FGHArrowEffect ReadEffect(FGHArrowEffect::EKind Kind, TFunctionRef<double(EGHParam)> Read) const;
        FString ValidateEffects(TFunctionRef<double(EGHParam)> Read) const;
    };

    const FRangedProfile* FindRanged(EEntry Entry);
    int32 MagazineCount();
}
