#pragma once

#include "CoreMinimal.h"
#include "Misc/TVariant.h"
#include "Planet/GHPlanetFrame.h"

class UWorld;
struct FCollisionResponseParams;

namespace GH::AI
{
    struct FWildCostStep;
    inline constexpr double WildClearance = 54.;
    inline constexpr double WildLookAhead = 40.;
    inline constexpr double MaxSampleInterval = 30.;
    inline constexpr double MaxStepHeight = 30.;

    // 从一处起点向任意切向试步时，覆盖探地、扫掠和落点前探的保守半径。
    double StepRadius(double TravelCm, double ClearanceCm = WildClearance);

    struct FTraversalContext
    {
        UWorld& World;
        FVector HomeCm;
        double LeashCm;
        double ClearanceCm = WildClearance;
        FWildCostStep* Cost = nullptr;
        Planet::FPlanetFrame Coordinates = Planet::FrameFor(&World);
    };

    enum class ESurfaceUse : uint8 { Plan, Walk, Push };

    struct FSurfaceSegment
    {
        FVector EndCm;
        double LengthCm; // 沿各支撑点累计的三维长度
    };

    enum class ETraceFailure : uint8 { Invalid, NoSupport, StepHeight, Leash, Blocked };
    struct FTraceFailure
    {
        ETraceFailure Reason;
        double PrefixCm; // 只有整步高差超限时，普通行走才可重验较短的前缀
    };
    using FTraceResult = TVariant<FSurfaceSegment, FTraceFailure>;

    bool Ground(UWorld& World, const Planet::FPlanetFrame& Coordinates, const FVector& Up,
        double Start, double End, FVector& Point, double MinUp = .88);
    const FCollisionResponseParams& FixedSurfaceResponses();

    FTraceResult TraceSegment(const FTraversalContext& Context, const FVector& From, const FVector& Forward,
        double TravelCm, ESurfaceUse Use);
}
