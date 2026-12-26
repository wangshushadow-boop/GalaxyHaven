#pragma once

#include "Building/GHBlueprintTypes.h"
#include "Building/GHBuildRequest.h"

namespace GH::Building::Blueprint
{
    EPlacement FitAssembly(TConstArrayView<FPiece> Scene,const FHitResult& Hit,
        const FBlueprintDesign& Source,FGHBuildRequest& Request,FPiece& Anchor,FBlueprintDesign& Design,
        FVector& Contact, const FBuildingGrid* Grid, Module::FSnapGuide* Guide);
    void Orient(FPiece& Part, const FTransform& Base, int32 Quarters, bool bMirror);
    bool ValidGroups(const FBlueprintDesign& Design);
    bool CaptureGroups(TConstArrayView<FPiece> Original, FBlueprintDesign& Result);
    EPlacement ValidateLayout(const FBlueprintDesign& Design);
    FPiece GeometryOnly(const FPiece& Source);
    EPlacement Expand(const TArray<FPiece>& Parts, const FBlueprintDesign& Design, const FPiece& Anchor,
        FConstructionPlan& Out, bool bRefit = false, const FBuildingGrid* Grid = nullptr);
}
