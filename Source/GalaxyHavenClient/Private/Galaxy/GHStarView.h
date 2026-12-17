#pragma once

#include "Galaxy/GHGalaxyGameState.h"

// 所有绘制与鼠标命中都使用同一套 Slate 局部坐标。平移量用星盘半径为单位。
struct FGHStarView
{
    float Zoom = 1;
    FVector2f Offset = FVector2f::ZeroVector;
    int32 Selected = 0;

    float Radius(FVector2f Size) const
    {
        return FMath::Max(1.f, FMath::Min(Size.X, Size.Y) * .46f) * Zoom;
    }

    FVector2f Project(FVector2f Position, FVector2f Size) const
    {
        return Size * .5f + (FVector2f(Position.X, -Position.Y) + Offset) * Radius(Size);
    }

    void Pan(FVector2f Delta, FVector2f Size)
    {
        Offset += Delta / Radius(Size);
        Offset.X = FMath::Clamp(Offset.X, -1.f, 1.f);
        Offset.Y = FMath::Clamp(Offset.Y, -1.f, 1.f);
    }

    void ZoomAt(float Steps, FVector2f Cursor, FVector2f Size)
    {
        const FVector2f Relative = Cursor - Size * .5f;
        const auto Anchor = Relative / Radius(Size) - Offset;
        Zoom = FMath::Clamp(Zoom * FMath::Pow(1.2f, Steps), .65f, 6.f);
        Pan(Relative - (Anchor + Offset) * Radius(Size), Size);
    }

    int32 Hit(const FGHGalaxyChart& Chart, FVector2f Cursor, FVector2f Size) const
    {
        int32 Best = INDEX_NONE;
        float Distance = TNumericLimits<float>::Max();
        for (int32 I = 0; I < Chart.Planets.Num(); ++I)
        {
            const float D = (Project(Chart.Planets[I].Position, Size) - Cursor).SizeSquared();
            if (D < Distance && D <= FMath::Square(I == 0 ? 21.f : 15.f))
            {
                Distance = D;
                Best = I;
            }
        }
        return Best;
    }
};
