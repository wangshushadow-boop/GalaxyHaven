#pragma once

#include "CoreMinimal.h"

class ACharacter;
class AGHPlanetCharacter;
class USkeletalMeshComponent;
enum class EGHHeldItem : uint8;
class UDynamicMeshComponent;

namespace GH::Planet
{
    // 外观使用本地 UE 第三人称模板。碰撞和球形重力仍由 Gameplay 角色处理。
    struct FExplorerSuit
    {
        static bool Dress(ACharacter& Character);
        static void ShowEquipment(AGHPlanetCharacter& Character);
        static FTransform Grip(EGHHeldItem Item);
        static void AnimateEquipment(USkeletalMeshComponent& Mesh, TArray<FTransform>& Pose, bool bAuthored);
        bool Attach(ACharacter& Character);
        void UpdateShadow(const ACharacter& Character) const;

    private:
        TWeakObjectPtr<UDynamicMeshComponent> Shadow;
    };
}
