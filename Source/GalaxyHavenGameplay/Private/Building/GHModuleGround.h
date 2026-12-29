#pragma once

#include "Building/GHHomeBuilding.h"

class AGHHomeScene;
namespace GH::Building { class FBuildingGrid; }
namespace GH::Planet { struct FPlanetFrame; }

namespace GH::Building::Module
{
    FBox SolidBounds(const FPiece& Part);
    int32 GroundHeight(const FPiece& Part);
    EPlacement Ground(const FHitResult& Hit, int32 Turns, FPiece& Part, FQuat Frame, FQuat Twist = FQuat::Identity);
    FVector GroundOrigin(const FPiece& P);
    const FPiece* GroundAnchor(TConstArrayView<FPiece> Parts, FVector Point, FVector Up,
        const FBuildingGrid* Index, int32 IgnoreId = 0);
    void AlignGround(TConstArrayView<FPiece> Parts, FPiece& Part, const FHitResult* Surface = nullptr,
        const FBuildingGrid* Index = nullptr);
    EPlacement CheckGround(const UWorld& World, FPiece& Part);
    TSet<int32> AffectedFootings(const FBuildingGrid* Grid, TConstArrayView<FPiece> Parts,
        const Planet::FPlanetFrame& Frame, const TSet<FIntVector>& Points);
    bool EnsurePart(AGHHomeScene* Scene, const FPiece& Part);
    bool EnsureFootingAreas(AGHHomeScene& Scene, TConstArrayView<FPiece> Parts, const TSet<int32>& Slots);
    uint16 GroundContacts(const UWorld& World, const FPiece& Part);
}
