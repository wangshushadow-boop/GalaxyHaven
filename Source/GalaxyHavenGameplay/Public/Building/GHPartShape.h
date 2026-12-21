#pragma once

#include "Building/GHHomeBuilding.h"
#include "Inventory/GHMaterials.h"

namespace GH::Building::Module
{
    struct FShapeDefinition
    {
        EGHShape Shape;
        FText Label;
        FIntVector Size; // 局部包围体的全长，单位厘米。
    };

    GALAXYHAVENGAMEPLAY_API TConstArrayView<FShapeDefinition> Catalog();
    GALAXYHAVENGAMEPLAY_API const FShapeDefinition* Find(EGHShape Shape);
    GALAXYHAVENGAMEPLAY_API int32 Cost(FGHPartSpec Spec);
    GALAXYHAVENGAMEPLAY_API FText MaterialName(uint8 Material);
    GALAXYHAVENGAMEPLAY_API void GetIngredients(FGHPartSpec Spec, Inventory::FAmounts& Out);
    GALAXYHAVENGAMEPLAY_API double Mass(const FPiece& Part);
    GALAXYHAVENGAMEPLAY_API double CapacityKN(const FPiece& Part);
    GALAXYHAVENGAMEPLAY_API FTransform Pose(const FPiece& Part);
    GALAXYHAVENGAMEPLAY_API FVector Extent(const FPiece& Part);
    GALAXYHAVENGAMEPLAY_API TArray<Wall::FBoxPart> Boxes(const FPiece& Part);
    // 接触面中心和从支座指向新件的带符号轴（±1/±2/±3），均在新件的根坐标系内。
    GALAXYHAVENGAMEPLAY_API bool Contact(const FPiece& Lower, const FPiece& Upper, FVector& Local, int32& Direction);
    GALAXYHAVENGAMEPLAY_API bool Supports(const FPiece& Lower, const FPiece& Upper);
}
