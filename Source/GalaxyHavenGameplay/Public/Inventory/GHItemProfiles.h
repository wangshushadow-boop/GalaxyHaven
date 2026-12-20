#pragma once

#include "CoreMinimal.h"
#include "Planet/GHEquipment.h"
#include "GHItemProfiles.generated.h"

UCLASS(Config=Game)
class UGHWeaponVisualSettings final : public UObject
{
    GENERATED_BODY()
public:
    UPROPERTY(Config) TArray<FString> Visuals;
};

namespace GH::Pack
{
    // 专服只核对命名和行为兼容性。模型与贴图只在客户端换装时加载。
    struct FWeaponVisual
    {
        FName Key;
        EGHHeldItem Hand = EGHHeldItem::Empty;
        FString Mesh;
        FString Texture;
        float Scale = 1.f;
    };

    GALAXYHAVENGAMEPLAY_API const FWeaponVisual* FindWeaponVisual(FName Key);
    bool ValidItemProfiles(EGHHeldItem Hand, FName Attack, FName Visual);
    uint32 ItemProfilesHash();
}
