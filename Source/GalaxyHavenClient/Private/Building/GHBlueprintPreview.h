#pragma once

#include "Building/GHBlueprintTypes.h"

class ULineBatchComponent;

namespace GH::Building
{
    // 所有子盒共用一个线段批次。组件归相机，不挂到建筑上，不参与射线或物理。
    class FBlueprintPreview
    {
    public:
        void Clear();
        void Add(const FPiece& Piece, FLinearColor Tint);
        void MarkOrigin(const FTransform& Floor);
        void MarkStairs(const FPiece& Stairs);
        void Show(AActor& Camera);

    private:
        TWeakObjectPtr<ULineBatchComponent> Lines;
        struct FBoxOutline
        {
            FVector Center, Extent;
            FQuat Rotation;
            FLinearColor Color;
        };
        TArray<FBoxOutline> Boxes;
    };
}
