#pragma once

#include "Building/GHHomeBuilding.h"
#include "Inventory/GHMaterials.h"

namespace GH::Building::Module
{
    struct FShapeDefinition
    {
        EGHShape Shape;
        FText Label;
        FIntVector Size; // 方材沿局部 Z 方向延伸，单位厘米。
    };

    inline constexpr int32 PitchCm = 20;
    inline constexpr double HalfWidth = .5 * PitchCm;
    inline constexpr double EdgeSnapCm = PitchCm*.3;
    // 只用于判定实体吻合，不控制吸附范围或库存报价。
    inline constexpr double ContactToleranceCm = .001;

    GALAXYHAVENGAMEPLAY_API TConstArrayView<FShapeDefinition> Catalog();
    // 目录按长度递增，库存与选材共用此列序，形状枚举只标识规格。
    inline int32 ShapeIndex(EGHShape Shape)
    {
        return Catalog().IndexOfByPredicate([Shape](const FShapeDefinition& Row) { return Row.Shape == Shape; });
    }
    GALAXYHAVENGAMEPLAY_API const FShapeDefinition* Find(EGHShape Shape);
    GALAXYHAVENGAMEPLAY_API double StockCm(EGHShape Shape);
    GALAXYHAVENGAMEPLAY_API double EndCm(const FGHPartSpec& Spec);
    GALAXYHAVENGAMEPLAY_API double SpanCm(const FGHPartSpec& Spec);
    // 侧面首末格心的局部 Z。截短保留原网格，无完整格心时取剩余段中心。
    GALAXYHAVENGAMEPLAY_API FVector2D SideGrid(const FGHPartSpec& Spec);
    GALAXYHAVENGAMEPLAY_API bool ValidSpec(const FGHPartSpec& Spec);
    GALAXYHAVENGAMEPLAY_API FText MaterialName(uint8 Material);
    GALAXYHAVENGAMEPLAY_API double CapacityKN(const FPartGeometry& Part);

    GALAXYHAVENGAMEPLAY_API uint8 EncodeRotation(int32 Turns);
    GALAXYHAVENGAMEPLAY_API FQuat Orientation(uint8 Rotation);
    GALAXYHAVENGAMEPLAY_API FVector TiltAxis(FQuat Rotation, bool bPreferY);
    // 按给定顺序保留每种不同姿态的首个旋转编号，位号与 Orientation 对应。
    GALAXYHAVENGAMEPLAY_API uint32 DistinctPoses(TConstArrayView<FPiece> Parts, TConstArrayView<uint8> Order);
    inline FQuat PlacementRotation(int32 Turns, const FQuat& Twist)
    {
        return Turns ? Orientation(EncodeRotation(Turns))*Twist : Twist;
    }
    GALAXYHAVENGAMEPLAY_API FQuat Orientation(const FPieceState& Part);
    GALAXYHAVENGAMEPLAY_API FQuat MirrorY(FQuat Q);
    inline bool ValidCenter(FVector Center)
    {
        return !Center.ContainsNaN() && Center.GetAbsMax() <= MAX_int32-1024.;
    }
    GALAXYHAVENGAMEPLAY_API bool SetCenter(FPiece& Part, FVector LocalCenter);

    // 两个世界接点是平头的中心。支座法线只辅助定向，测量可超过单根毛坯长度。
    GALAXYHAVENGAMEPLAY_API bool MeasureSpan(FGHPartSpec& Spec, FQuat& WorldRotation, FVector Start, FVector End,
        FVector StartNormal, FVector EndNormal, FVector SideHint = FVector::ZeroVector);
    GALAXYHAVENGAMEPLAY_API bool Span(FPiece& Part, FVector Start, FVector End,
        FVector StartNormal, FVector EndNormal, FVector SideHint = FVector::ZeroVector);
    GALAXYHAVENGAMEPLAY_API bool Shorten(FPiece& Part, bool bCutStart, double NewLengthCm);
    GALAXYHAVENGAMEPLAY_API bool SnapPoint(const FPiece& Host, FVector WorldPoint, FVector WorldNormal,
        FVector& OutWorld);

    // 完整方材使用一个长方体。钻损后的碰撞、绘制和体积由剩余实体决定。
    GALAXYHAVENGAMEPLAY_API void Mesh(const FPartGeometry& Part, TArray<FVector>& Vertices, TArray<int32>& Indices);
    GALAXYHAVENGAMEPLAY_API bool Supports(const FPiece& Lower, const FPiece& Upper);
}
