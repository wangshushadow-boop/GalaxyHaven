#pragma once

#include "Building/GHHomeBuilding.h"

namespace GH::Building::Geometry
{
    bool WithinDistanceSquared(const FPiece& Part, FVector Center, double Limit, bool bCollision);
    bool BlastHits(const FPiece& Part, FVector Center, double Radius);
    // 按现场顺序收集槽位。无需清单时只精查到首次命中。
    bool FindBlastTargets(const FBuildingGrid* Grid, TConstArrayView<FPiece> Parts,
        FVector Center, double Radius, TArray<int32>* Indices);
}
