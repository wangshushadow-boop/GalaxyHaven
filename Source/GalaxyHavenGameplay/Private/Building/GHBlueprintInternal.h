#pragma once

#include "Building/GHBlueprintTypes.h"

namespace GH::Building::Blueprint
{
    FBlueprintDesign Example(int32 Index);
    bool VisibleRoot(const FPiece& Root, const TArray<FPiece>& Added, bool bRebuild,
        TFunctionRef<bool(FVector)> Visible);
    EPlacement ValidateLayout(const FBlueprintDesign& Design);
    bool SameMember(const FPiece& P, const FPiece& Old);
    FPiece GeometryOnly(const FPiece& Source);
    EPlacement Expand(const TArray<FPiece>& Parts, const FBlueprintDesign& Design, const FPiece& Anchor,
        int32 Quarters, bool bMirror, const FBuildSite* Site, FConstructionPlan& Out);
}
