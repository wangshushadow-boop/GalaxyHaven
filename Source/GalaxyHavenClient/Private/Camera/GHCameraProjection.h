#pragma once

#include "CoreMinimal.h"
#include "Layout/Geometry.h"
#include "SceneView.h"

// 逻辑取点和画面标记共用坐标换算，分别使用各自的视图矩阵。
struct FGHCameraProjection
{
    explicit operator bool() const { return Focal > 0.; }
    bool Project(FVector World, FVector2f& Local) const;
    bool ProjectAbsolute(FVector World, FVector2D& Absolute) const;
    bool Ray(FVector2D Absolute, FVector& Origin, FVector& Direction) const;
    double Depth(FVector World) const { return (World - Eye).Dot(Forward); }
    double PixelsPerDepth(double Width) const { return Width * Focal; }
    double AbsolutePixelsPerDepth() const { return PixelsPerDepth(Geometry.GetAbsoluteSize().X); }
    // 在指定世界点的深度上换算屏幕位移。无需将该点投回窗口内。
    FVector WorldDelta(FVector World, FVector2D Pixels) const
    {
        if (!*this) return FVector::ZeroVector;
        const double Z = Depth(World);
        const double ScaleAtUnit = AbsolutePixelsPerDepth();
        return Z > 0. && ScaleAtUnit > 0. ? (Right*Pixels.X-Up*Pixels.Y)*(Z/ScaleAtUnit) : FVector::ZeroVector;
    }

    FVector Eye = FVector::ZeroVector;
    FVector Right = FVector::ZeroVector;
    FVector Up = FVector::ZeroVector;

private:
    friend class FGHCamera;
    friend struct FGHRenderedView;
    static FGHCameraProjection FromData(const FSceneViewProjectionData& Data, const FGeometry& Geo);
    FVector Forward = FVector::ZeroVector;
    double Focal = 0.;
    FGeometry Geometry;
    FIntRect Lens;
    FIntPoint Offset;
    FVector2D Scale;
    FMatrix Matrix;
};

// 只复制本帧主视图的投影数据，不持有 UE 的视图或 Slate 控件。
struct FGHRenderedView
{
    void Capture(const FSceneView& View);
    FGHCameraProjection Projection(const FGeometry& Geo) const;
    void Reset() { Frame = MAX_uint64; }

private:
    uint64 Frame = MAX_uint64;
    FSceneViewProjectionData Data;
};
