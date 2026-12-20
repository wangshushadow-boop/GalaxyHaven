#pragma once

#include "CoreMinimal.h"

namespace GH::Melee
{
    // 未写死数值的字段绑定对应的 Melee 调参键，按下时才读取当前世界的值。
    struct FWeaponProfile
    {
        TOptional<double> ReachCm, HalfAngleDeg, OffsetMs;
    };

    const FWeaponProfile* FindWeaponProfile(FName Name);
    GALAXYHAVENGAMEPLAY_API bool HasWeaponProfile(FName Name);
    GALAXYHAVENGAMEPLAY_API int32 WeaponProfilesVersion();
    bool ContactWindowsValid(TConstArrayView<double> Values);
}
