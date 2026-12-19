#pragma once

#include "Building/GHBlueprintTypes.h"

namespace GH::Building::Blueprint
{
    EPlacement ValidateLayout(const FBlueprintDesign& Design);
    bool FullWall(const TArray<uint8>& Cells);
    FPiece GeometryOnly(const FPiece& Source);
    EPlacement Expand(const TArray<FPiece>& Parts, const FBlueprintDesign& Design, const FPiece& Anchor,
        int32 Quarters, bool bMirror, const FBuildSite* Site, FBlueprintPlan& Out);
    EPlacement CheckSpace(const UWorld& World, const TArray<FPiece>& Pieces, FPiece& Part,
        const FGHBuildTuning& Settings, bool bSnap);

    // Existing 只取受影响根的在场静态件。新增件已经持有本次暂定 ID。
    EPlacement CheckBatch(const TArray<FPiece>& Existing, const TArray<FPiece>& Added,
        const FGHBuildTuning& Settings, double Scale, int32& Rejected);
}
