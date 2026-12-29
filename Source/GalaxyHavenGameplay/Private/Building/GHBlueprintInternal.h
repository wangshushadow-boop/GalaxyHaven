#pragma once

#include "Building/GHBlueprintTypes.h"
#include "Building/GHBuildRequest.h"

namespace GH::Building::Module { struct FPlacementSeats; }

namespace GH::Building::Blueprint
{
    EPlacement FitAssembly(TConstArrayView<FPiece> Scene,const FHitResult& Hit,
        const FPlacement& Source,FGHBuildRequest& Request,FPiece& Anchor,TArray<FPiece>& Fitted,
        Module::FPlacementSeats& Seats, const FBuildingGrid* Grid, const FQuat* Heading);
    bool Orient(FPiece& Part, const FTransform& Pose, FQuat Rotation, bool bMirror);
    bool RebaseDraft(FPiece& Part, const FTransform& Floor);
    bool ValidGroups(const FBlueprintDesign& Design);
    EPlacement CaptureGroups(TConstArrayView<FPiece> Parts, TConstArrayView<int32> Indices, FBlueprintDesign& Result);
    EPlacement ValidateLayout(const FBlueprintDesign& Design);
    FPiece GeometryOnly(const FPiece& Source);
    void RemapPart(FPiece& Part, const TMap<int32,int32>& Ids);
    EPlacement Expand(const TArray<FPiece>& Parts, const FPlacement& Placement, const FPiece& Anchor,
        FConstructionPlan& Out, const TMap<int32,int32>* Refit = nullptr, const FBuildingGrid* Grid = nullptr,
        const FPendingParts* Accepted = nullptr);
}
