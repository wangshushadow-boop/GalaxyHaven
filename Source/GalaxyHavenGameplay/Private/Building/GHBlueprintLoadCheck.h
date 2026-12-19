#pragma once

#include "Building/GHHomeBuilding.h"

namespace GH::Building
{
    void CheckBlueprintLoad(const UWorld& World, const TArray<FPiece>& Parts, const TArray<FPiece>& Added);
    void CheckBlueprintCollapse(const UWorld& World, const TArray<FPiece>& Parts, const TArray<FPiece>& Pending,
        TConstArrayView<int32> Floors);
}
