#pragma once

#include "Building/GHHomeBuilding.h"

class UDynamicMeshComponent;
class UMaterialInterface;

namespace GH::Building
{
    // 与家园相机同生命周期。只为已确认的构件创建碰撞。
    class FBuildingView
    {
    public:
        void Sync(AActor& Scene, UMaterialInterface* Material, FVector Center);
        void ShowPreview(AActor& Scene, UMaterialInterface* Material, const FPiece& Piece, bool bReady);
        void HidePreview();

    private:
        FVector PreviewExtent = FVector::ZeroVector;
        TWeakObjectPtr<UDynamicMeshComponent> Preview;
        EPart PreviewKind = EPart::Foundation;
        bool bValid = false;
    };
}
