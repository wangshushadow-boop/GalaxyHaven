#pragma once

#include "CoreMinimal.h"
#include "UObject/StrongObjectPtr.h"

class AGHGalaxyGameState;
class UDynamicMeshComponent;
class UMaterialInstanceDynamic;
class UMaterialInterface;

namespace GH::Building
{
    // 只替换镜头和当前层之间的建筑外观。碰撞、命中组件与可见性通道保持原样。
    class FBuildingSection
    {
    public:
        void Update(const AGHGalaxyGameState& State, int32 FloorId, int32 Level, FVector Camera);
        void Restore();

    private:
        struct FFaded
        {
            TWeakObjectPtr<UDynamicMeshComponent> Mesh;
            TStrongObjectPtr<UMaterialInterface> Material;
        };
        TArray<FFaded> Faded;
        TWeakObjectPtr<UMaterialInstanceDynamic> Transparent;
        int32 LastId = 0, LastLevel = INDEX_NONE, Revision = INDEX_NONE;
        FVector LastEye = FVector::ZeroVector;
    };
}
