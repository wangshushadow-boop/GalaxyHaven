#pragma once

#include "Building/GHBlueprintTypes.h"

namespace GH::Building::Blueprint
{
    // 原件只能在实际移动并改变接地状态时切换地锚。新根的身份与坐标另由整批场景复核。
    bool MayReanchor(const FPieceState& Old, const FPieceState& Moved);

    // 对照现场几何只改动有差异的拼装件。所有输入仍经现场选择与授权校验。
    EPlacement PlanRefit(UWorld& World, const TArray<FPiece>& Parts, const FBlueprintDesign& Design,
        const TArray<int32>& Selected, int32 Base, int32 Revision, const TArray<int32>& Available, FConstructionPlan& Out);
}
