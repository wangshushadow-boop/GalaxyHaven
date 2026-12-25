#pragma once

#include "Building/GHHomeBuilding.h"

namespace GH::Building::Module
{
    EPlacement Ground(const UWorld& World, const FHitResult& Hit, int32 Turns, FPiece& Part);
    // 单件点放时与附近已落地件共用格线，整组展开后不能逐件改位。
    void AlignGround(TConstArrayView<FPiece> Parts, FPiece& Part);
    EPlacement CheckGround(const UWorld& World, FPiece& Part);
    FVector Footing(const FPiece& Part, int32 Index);
    FVector BearingCenter(const FPiece& Part);
    uint16 GroundContacts(const UWorld& World, const FPiece& Part, bool& bBuried);
}
