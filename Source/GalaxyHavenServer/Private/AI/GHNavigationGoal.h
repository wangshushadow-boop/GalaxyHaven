#pragma once

#include "AI/GHWildDecision.h"

namespace GH::AI
{
    struct FTraversalContext;
    struct FWildCostStep;

    inline constexpr double WildHomeRange = 160.;
    inline bool AtHome(double DistanceCm) { return DistanceCm < WildHomeRange; }

    struct FSurfaceGoal
    {
        static constexpr double PointTolerance = 1.;
        EWildGoal Type = EWildGoal::Point;
        FVector CenterCm = FVector::ZeroVector;
        double BiteRangeCm = 0.;

        double Range() const;
        FBox ProjectionBounds(const FTraversalContext& Context) const;
        bool ProjectPoint(const FTraversalContext& Context);
        bool Reached(const FVector& Position, const AGHWildBeast& Beast, FWildCostStep* Cost) const;

        // 调用方探测候选并对真实落点判达。Point 使用投影后的目标副本。
        bool ForEachFinish(const FTraversalContext& Context, const FVector& From, double LimitCm,
            TFunctionRef<bool(const FVector& Direction, double TravelCm)> Visit) const;
    };
}
