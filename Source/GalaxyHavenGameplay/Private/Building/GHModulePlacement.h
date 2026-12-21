#pragma once

#include "Building/GHBuildRequest.h"

class AGHPlanetCharacter;
namespace GH::Building { struct FConstructionPlan; }

namespace GH::Building::Module
{
    EPlacement Repeat(const TArray<FPiece>& Parts, const FPiece& Origin, FVector Eye, FVector Aim,
        FIntPoint& End, FConstructionPlan& Plan);
    EPlacement Fit(const FPiece& Host, FVector Point, FVector Normal, int32 Turns, FPiece& Part);
    EPlacement Preview(const AGHPlanetCharacter& Pawn, const TArray<FPiece>& Parts, const FHitResult& Hit,
        FGHPartSpec Spec, int32 Turns, FPiece& Part, FGHBuildRequest& Request);
}
