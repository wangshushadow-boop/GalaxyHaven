#pragma once

#include "CoreMinimal.h"

enum class EGHParam : uint16;

namespace GH::Melee
{
    // 未写死数值的字段绑定对应的 Melee 调参键，按下时才读取当前世界的值。
    struct FWeaponProfile
    {
        TOptional<double> ReachCm, HalfAngleDeg, OffsetMs;
        int32 DrainBp = 0;
    };

    const FWeaponProfile* FindWeaponProfile(FName Name);
    GALAXYHAVENGAMEPLAY_API bool HasWeaponProfile(FName Name);
    bool FitsWindows(double Offset, TFunctionRef<double(EGHParam)> Read);
    bool ContactWindowsValid(TFunctionRef<double(EGHParam)> Read);
}
