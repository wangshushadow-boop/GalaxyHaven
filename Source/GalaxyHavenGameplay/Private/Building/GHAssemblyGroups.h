#pragma once

#include "Building/GHBlueprintInternal.h"
#include <gametools/building/assembly.hpp>

namespace GH::Building::Assembly
{
    namespace Rules = gametools::building;
    inline constexpr Rules::AssemblyLimits Limits{MaxDesignParts, MaxDesignGroups, MaxPathEntries};
    Rules::AssemblyView ReadGroups(const FBlueprintDesign& Design);
    void WriteGroups(FBlueprintDesign& Design, const Rules::AssemblyPlan& Plan);
    bool ValidGroupData(const FBlueprintDesign& Design);
}

namespace GH::Building::Blueprint
{
    bool ValidPath(TConstArrayView<int32> Path);
    void WritePaths(const Assembly::Rules::AssemblyIndex& Index, int32 Instance, TArray<FPiece>& Built);
    bool AssignGroups(const FBlueprintDesign& Design, int32 Instance, TArray<FPiece>& Built);
}
