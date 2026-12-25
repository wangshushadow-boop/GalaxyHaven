#pragma once

#include "Building/GHBlueprintTypes.h"

namespace GH::Building::Blueprint
{
    void Orient(FPiece& Part, const FTransform& Base, int32 Quarters, bool bMirror);
    bool ValidGroups(const FBlueprintDesign& Design);
    bool CaptureGroups(TConstArrayView<FPiece> Original, FBlueprintDesign& Result);
    void ApplyGroups(const FBlueprintDesign& Design, const FBuildSite* Site, FConstructionPlan& Plan);
    FBlueprintDesign Example(int32 Index);
    bool VisibleRoot(const FPiece& Root, const TArray<FPiece>& Added, bool bRebuild,
        TFunctionRef<bool(FVector)> Visible);
    EPlacement ValidateLayout(const FBlueprintDesign& Design);
    bool SameMember(const FPiece& P, const FPiece& Old);
    FPiece GeometryOnly(const FPiece& Source);
    EPlacement Expand(const TArray<FPiece>& Parts, const FBlueprintDesign& Design, const FPiece& Anchor,
        int32 Quarters, bool bMirror, const FBuildSite* Site, FConstructionPlan& Out);
}
