#pragma once

#include "Building/GHBuildRequest.h"
#include <gametools/building/pattern.hpp>

namespace GH::Building::Construction
{
    // 两种拖建各自选择叠层轴。保留 UE 的半格取整和局部厘米坐标，阵列只处理整数格。
    struct FDragPlane
    {
        FDragPlane(int32 Axis, FVector Size, double RayAlongAxis)
            : U(Axis == 0 ? 1 : 0), V(Axis == 2 ? 1 : 2), W(Axis), Step(Size)
        {
            if (RayAlongAxis >= 0.) Step[W] = -Step[W];
        }

        gametools::building::PatternPlan Plan(FGHBuildRequest& Request, FVector Delta,
            gametools::building::PatternLimits Limits) const
        {
            const auto Grid = gametools::building::plan_pattern(
                FMath::RoundToInt32(Delta[U] / Step[U]), FMath::RoundToInt32(Delta[V] / Step[V]),
                Request.Layers, Request.Pattern == EGHBuildPattern::Line, Limits);
            Request.EndOffset = FIntPoint(Grid.end_u, Grid.end_v);
            return Grid;
        }

        FVector Offset(const std::array<int32, 3>& Cell) const
        {
            FVector Result;
            Result[U] = Cell[0] * Step[U];
            Result[V] = Cell[1] * Step[V];
            Result[W] = Cell[2] * Step[W];
            return Result;
        }

        const int32 U, V, W;
        FVector Step;
    };
}
