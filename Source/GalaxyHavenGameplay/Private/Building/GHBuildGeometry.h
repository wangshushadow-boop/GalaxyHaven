#pragma once

#include "Building/GHHomeBuilding.h"

namespace GH::Building::Geometry
{
    bool WithinDistanceSquared(const FPiece& Part, FVector Center, double Limit, bool bCollision);
    bool BlastHits(const FPiece& Part, FVector Center, double Radius);
}
