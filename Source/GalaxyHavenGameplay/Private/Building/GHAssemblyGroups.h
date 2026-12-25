#pragma once

#include "Building/GHBlueprintInternal.h"

namespace GH::Building::Blueprint
{
    bool ValidPath(TConstArrayView<int32> Path);
    void AssignGroups(const FBlueprintDesign& Design, int32 Instance, TArray<FPiece>& Built);
    bool LockBridgeSeats(FBuildSite& Site, TConstArrayView<FPiece> Parts);
}
