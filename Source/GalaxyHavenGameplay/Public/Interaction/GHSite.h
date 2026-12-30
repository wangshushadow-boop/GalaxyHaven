#pragma once

#include "CoreMinimal.h"

namespace GH::Interaction
{
    enum class ESiteResult { Ready, Miss, TooFar, Overlap, Blocked, Pending, Protected };

    // 观察视点可以在操作球外，球心与半径由各工具决定。
    struct FSiteArea
    {
        FVector Center;
        double RadiusCm;

        bool Contains(FVector Point) const
        {
            return !Point.ContainsNaN() && FVector::DistSquared(Point,Center) <= FMath::Square(RadiusCm + .001);
        }

        // 覆盖球的远端并多探测一段供越界红框使用。拒绝超出厘米精度的异常射线。
        static constexpr double PreviewMarginCm = 3000.;
        double TraceLengthCm(FVector Eye) const
        {
            const double Distance = FVector::Dist(Eye,Center);
            return Distance <= (1 << 23) ? FMath::Max(Distance,RadiusCm)+RadiusCm+PreviewMarginCm : 0.;
        }
    };
}
