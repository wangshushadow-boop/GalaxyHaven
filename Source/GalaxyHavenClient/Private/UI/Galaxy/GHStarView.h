#pragma once

#include "Camera/GHChartCamera.h"
#include "Galaxy/GHGalaxyChart.h"

struct FGHStarView
{
    FGHChartCamera Camera;
    int32 Selected = 0;

    int32 Hit(const FGHGalaxyChart& Chart, FVector2f Cursor, FVector2f Size) const
    {
        int32 Best = INDEX_NONE;
        float Distance = TNumericLimits<float>::Max();
        for (int32 I = 0; I < Chart.Planets.Num(); ++I)
        {
            const float D = (Camera.Project(Chart.Planets[I].Position, Size) - Cursor).SizeSquared();
            if (D < Distance && D <= FMath::Square(I == 0 ? 21.f : 15.f))
            {
                Distance = D;
                Best = I;
            }
        }
        return Best;
    }
};
