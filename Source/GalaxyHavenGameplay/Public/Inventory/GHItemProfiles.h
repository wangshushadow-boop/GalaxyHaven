#pragma once

#include "CoreMinimal.h"
#include "Inventory/GHItemTypes.h"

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
}
