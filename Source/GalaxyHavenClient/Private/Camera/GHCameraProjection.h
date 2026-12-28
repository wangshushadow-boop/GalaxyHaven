#pragma once

#include "CoreMinimal.h"
#include "Layout/Geometry.h"

// 一次绘制或取点共用 UE 当前可见的视图，不能跨帧保存。
struct FGHCameraProjection
{
    explicit operator bool() const { return Focal > 0.; }
    bool Project(FVector World, FVector2f& Local) const;
    bool ProjectAbsolute(FVector World, FVector2D& Absolute) const;
    bool Ray(FVector2D Absolute, FVector& Origin, FVector& Direction) const;
    double Depth(FVector World) const { return (World - Eye).Dot(Forward); }
    double PixelsPerDepth(double Width) const { return Width * Focal; }
    double AbsolutePixelsPerDepth() const { return PixelsPerDepth(Geometry.GetAbsoluteSize().X); }

    FVector Eye = FVector::ZeroVector;
    FVector Right = FVector::ZeroVector;
    FVector Up = FVector::ZeroVector;

private:
    friend class FGHCamera;
    FVector Forward = FVector::ZeroVector;
    double Focal = 0.;
    FGeometry Geometry;
    FIntRect Lens;
    FIntPoint Offset;
    FVector2D Scale;
    FMatrix Matrix;
};
