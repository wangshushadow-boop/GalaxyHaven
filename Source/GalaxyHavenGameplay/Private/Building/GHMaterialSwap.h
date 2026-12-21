#pragma once

#include "Building/GHConstruction.h"

namespace GH::Building
{
    // 整件原位换料，按原形状的新配方收费。孔洞、旧断边和外观都不变。
    EPlacement PlanMaterialSwap(const TArray<FPiece>& Parts, int32 TargetId, uint8 Material,
        FLoadRules Rules, FPiece& Preview, FConstructionCost& Quote);
}
