#pragma once

#include "DynamicMesh/DynamicMesh3.h"

class AGHHomeScene;
class UMaterialInterface;

namespace GH::Planet
{
    class FHomeTerrain;
    void ColorSurface(UE::Geometry::FDynamicMesh3& Mesh, FIntVector Origin, const FHomeTerrain& Field, bool bGround);
    void BindVegetation(AGHHomeScene& Scene, TSharedRef<const FHomeTerrain> Field, UMaterialInterface* Material);
    UE::Geometry::FDynamicMesh3 BuildSky();
}
