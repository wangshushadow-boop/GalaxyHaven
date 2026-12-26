#pragma once

#include "CoreMinimal.h"
#include "UObject/StrongObjectPtr.h"

class AGHGalaxyGameState;
class UDynamicMeshComponent;
class UMaterialInstanceDynamic;
class UMaterialInterface;

namespace GH::Building
{
    // 只替换镜头和当前预览之间的建筑外观。碰撞、命中组件与可见性通道保持原样。
    class FBuildingSection
    {
    public:
        void Update(const AGHGalaxyGameState& State, FVector Target, FVector Camera);
        void Restore();

    private:
        struct FFaded
        {
            TWeakObjectPtr<UDynamicMeshComponent> Mesh;
            TStrongObjectPtr<UMaterialInterface> Material;
        };
        TArray<FFaded> Faded;
        TWeakObjectPtr<UMaterialInstanceDynamic> Transparent;
        int32 Revision = INDEX_NONE;
        FVector LastTarget = FVector::ZeroVector;
        FVector LastEye = FVector::ZeroVector;
    };
}
