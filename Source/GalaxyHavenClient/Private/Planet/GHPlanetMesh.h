#pragma once

#include "DynamicMesh/DynamicMesh3.h"

namespace GH::Planet
{
    class FHomeTerrain;
    void ColorSurface(UE::Geometry::FDynamicMesh3& Mesh, FIntVector Origin, const FHomeTerrain& Field, bool bGround);
    UE::Geometry::FDynamicMesh3 BuildSky();
}
