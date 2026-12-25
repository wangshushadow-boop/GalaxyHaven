#pragma once

#include "Building/GHBlueprintTypes.h"

namespace GH::Building::Blueprint
{
    // 对照现场几何只改动有差异的拼装件。所有输入仍经现场选择与授权校验。
    EPlacement PlanRefit(const UWorld& World, const TArray<FPiece>& Parts, const FBlueprintDesign& Design,
        const TArray<int32>& Selected, int32 Base, int32 Revision, FConstructionPlan& Out);
}
