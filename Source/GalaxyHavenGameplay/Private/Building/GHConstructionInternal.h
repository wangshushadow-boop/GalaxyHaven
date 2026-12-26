#pragma once

#include "Building/GHConstruction.h"

struct FGHInventorySnapshot;
namespace GH::Building { class FBuildingGrid; }

namespace GH::Building::Construction
{
    EPlacement Span(const TArray<FPiece>& Parts, const FGHInventorySnapshot& Bag, FGHBuildRequest& Request,
        const FHitResult& Start, const FHitResult& End, FConstructionPlan& Plan,
        const FBuildingGrid* Grid = nullptr, const FBuildArea* Area = nullptr, Module::FSnapGuide* Guide = nullptr);
    EPlacement CheckCut(const TArray<FPiece>& Parts, FConstructionPlan& Plan, FLoadRules Rules);
    EPlacement CheckStructure(const TArray<FPiece>& Parts, FConstructionPlan& Out,
        const FGHBuildTuning& Settings, FLoadRules Rules, bool bDrag = false);

}
