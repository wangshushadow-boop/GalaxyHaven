#pragma once

#include "Building/GHHomeBuilding.h"

namespace GH::Building { class FBuildingGrid; }

namespace GH::Building::Module
{
    FBox SolidBounds(const FPiece& Part);
    int32 GroundHeight(const FPiece& Part);
    FQuat GravityFrame(FVector Point);
    void OffsetOnSurface(FPiece& Part, FIntPoint OffsetCm);
    EPlacement Ground(const FHitResult& Hit, int32 Turns, FPiece& Part,
        FQuat Twist = FQuat::Identity, bool bFreeAlign = false);
    FVector GroundOrigin(const FPiece& P);
    void AlignGround(TConstArrayView<FPiece> Parts, FPiece& Part, const FHitResult* Surface = nullptr,
        const FBuildingGrid* Index = nullptr);
    EPlacement CheckGround(const UWorld& World, FPiece& Part);
    FVector Footing(const FPiece& Part, int32 Index);
    uint16 GroundContacts(const UWorld& World, const FPiece& Part);
}
