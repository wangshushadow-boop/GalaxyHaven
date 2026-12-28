#pragma once

#include "CoreMinimal.h"

// 星图只需二维正交变换，绘制和命中共用 Slate 局部坐标。
class FGHChartCamera
{
public:
    float Magnification() const { return Zoom; }
    void Reset() { *this = {}; }
    void Center(FVector2f Position)
    {
        Zoom = FMath::Max(2.f, Zoom);
        Offset = FVector2f(-Position.X, Position.Y);
    }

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

private:
    float Zoom = 1;
    FVector2f Offset = FVector2f::ZeroVector;
};
