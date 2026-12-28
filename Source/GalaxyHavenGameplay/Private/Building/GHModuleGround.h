#pragma once

#include "Building/GHHomeBuilding.h"

class AGHHomeScene;
namespace GH::Building { class FBuildingGrid; }

namespace GH::Building::Module
{
    FBox SolidBounds(const FPiece& Part);
    int32 GroundHeight(const FPiece& Part);
    FQuat GravityFrame(FVector Point);
    void OffsetOnSurface(FPiece& Part, FIntPoint OffsetCm);
    EPlacement Ground(const FHitResult& Hit, int32 Turns, FPiece& Part, FQuat Twist = FQuat::Identity);
    FVector GroundOrigin(const FPiece& P);
    void AlignGround(TConstArrayView<FPiece> Parts, FPiece& Part, const FHitResult* Surface = nullptr,
        const FBuildingGrid* Index = nullptr, bool bInherit = false);
    EPlacement CheckGround(const UWorld& World, FPiece& Part);
    TSet<int32> AffectedFootings(const FBuildingGrid* Grid, TConstArrayView<FPiece> Parts, FVector Center,
        const TSet<FIntVector>& Points);
    bool EnsurePart(AGHHomeScene* Scene, const FPiece& Part);
    bool EnsureFootingAreas(AGHHomeScene& Scene, TConstArrayView<FPiece> Parts, const TSet<int32>& Slots);
    uint16 GroundContacts(const UWorld& World, const FPiece& Part);
}
