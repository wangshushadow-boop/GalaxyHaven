#pragma once

#include "DynamicMesh/DynamicMesh3.h"
#include "Inventory/GHMaterials.h"

class AGHHomeScene;
class UDynamicMeshComponent;
class UMaterialInterface;

namespace GH::Planet
{
    class FHomeTerrain;
    // 星心为原点的纯显示组件。填入网格后再注册。
    UDynamicMeshComponent* MakeScenery(AGHHomeScene& Scene, UMaterialInterface* Material);
    FVector4f ShadeSurface(FVector PointM, FVector Normal, const FHomeTerrain& Field, Inventory::EResource Material);
    void ColorSurface(UE::Geometry::FDynamicMesh3& Mesh, FIntVector Origin, const FHomeTerrain& Field, bool bGround);
    void BindVegetation(AGHHomeScene& Scene, TSharedRef<const FHomeTerrain> Field, UMaterialInterface* Material);
    UE::Geometry::FDynamicMesh3 BuildSky();
}
