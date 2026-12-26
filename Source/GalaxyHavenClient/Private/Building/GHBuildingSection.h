#pragma once

#include "CoreMinimal.h"
#include "UObject/StrongObjectPtr.h"

class AGHGalaxyGameState;
class UDynamicMeshComponent;
class UGHBuildingBox;
class UMaterialInstanceDynamic;
class UMaterialInterface;

namespace GH::Building
{
    // 只替换镜头和当前预览之间的建筑外观。碰撞、命中组件与可见性通道保持原样。
    class FBuildingSection
    {
    public:
        void Update(const AGHGalaxyGameState& State, FVector Target, FVector Camera, int32 TargetId);
        void Restore();

    private:
        struct FFaded
        {
            TWeakObjectPtr<UDynamicMeshComponent> Mesh;
            TStrongObjectPtr<UMaterialInterface> Material;
        };
        void Apply(TSet<UGHBuildingBox*> Obstructions);
        TMap<TWeakObjectPtr<UGHBuildingBox>, FFaded> Faded;
        TStrongObjectPtr<UMaterialInstanceDynamic> Transparent;
        int32 Revision = INDEX_NONE;
        int32 LastTargetId = 0;
        FVector LastTarget = FVector::ZeroVector;
        FVector LastEye = FVector::ZeroVector;
    };
}
