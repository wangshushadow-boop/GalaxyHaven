#pragma once

#include "Building/GHBlueprintTypes.h"
#include "Building/GHBuildRequest.h"

namespace GH::Building::Blueprint
{
    EPlacement FitAssembly(TConstArrayView<FPiece> Scene,const FHitResult& Hit,
        const FBlueprintDesign& Source,FGHBuildRequest& Request,FPiece& Anchor,FBlueprintDesign& Design,
        FVector& Contact, const FBuildingGrid* Grid, Module::FSnapGuide* Guide);
    void Orient(FPiece& Part, const FTransform& Base, int32 Quarters, bool bMirror);
    bool RebaseDraft(FPiece& Part, const FTransform& Floor);
    bool ValidGroups(const FBlueprintDesign& Design);
    EPlacement CaptureGroups(TConstArrayView<FPiece> Parts, TConstArrayView<int32> Indices, FBlueprintDesign& Result);
    EPlacement ValidateLayout(const FBlueprintDesign& Design);
    FPiece GeometryOnly(const FPiece& Source);
    void RemapPart(FPiece& Part, const TMap<int32,int32>& Ids);
    EPlacement Expand(const TArray<FPiece>& Parts, const FBlueprintDesign& Design, const FPiece& Anchor,
        FConstructionPlan& Out, const TMap<int32,int32>* Refit = nullptr, const FBuildingGrid* Grid = nullptr,
        const FPendingParts* Accepted = nullptr);
}
