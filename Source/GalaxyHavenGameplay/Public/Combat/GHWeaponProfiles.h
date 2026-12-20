#pragma once

#include "CoreMinimal.h"
#include "GHWeaponProfiles.generated.h"

UCLASS(Config=Game)
class UGHWeaponSettings final : public UObject
{
    GENERATED_BODY()
public:
    UPROPERTY(Config) TArray<FString> Profiles;
};

namespace GH::Melee
{
    // 未写死数值的字段绑定对应的 Melee 调参键，按下时才读取当前世界的值。
    struct FWeaponProfile
    {
        TOptional<double> ReachCm, HalfAngleDeg, OffsetMs;
    };

    struct FWeaponProfiles
    {
        TMap<FName, FWeaponProfile> Rows;
        int32 Version = 0;
    };

    FString BuildWeaponProfiles(TConstArrayView<FString> Rows, FWeaponProfiles& Out);
    const FWeaponProfile* FindWeaponProfile(FName Name);
    GALAXYHAVENGAMEPLAY_API bool HasWeaponProfile(FName Name);
    GALAXYHAVENGAMEPLAY_API int32 WeaponProfilesVersion();
    bool ContactWindowsValid(TConstArrayView<double> Values);
}
