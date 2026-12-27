#pragma once

#include "Building/GHHomeBuilding.h"

namespace GH::Building { class FBuildingGrid; struct FPendingParts; }

namespace GH::Building::Load
{
    constexpr double WeightKN = .0098;
    constexpr double MomentKNm = 18.;

    // 按显式引用扩展受影响的地锚集合，邻近但没有接触的地锚不参与。
    void ExpandFloors(TSet<int32>& Roots, TConstArrayView<FPiece> Pieces);
    const FBuildingGrid* GridFor(const TArray<FPiece>& Parts, FLoadRules Rules);
    void Include(TSet<int32>& Roots, const FPiece& Changed, const TArray<FPiece>& Parts, const FBuildingGrid* Grid);
    // 试算槽位按现场在前、已接受成员在后的顺序排列。
    TArray<int32> Members(TSet<int32>& Roots, const TArray<FPiece>& Parts, const FBuildingGrid* Grid,
        const FPendingParts* Accepted = nullptr);
}
