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
    GALAXYHAVENGAMEPLAY_API bool ValidSpec(const FGHPartSpec& Spec);
    GALAXYHAVENGAMEPLAY_API FText MaterialName(uint8 Material);
    GALAXYHAVENGAMEPLAY_API double CapacityKN(const FPiece& Part);

    inline uint8 EncodeRotation(int32 Turns) { return uint8(Turns%4 * 6 + Turns/4); }
    inline int32 DecodeRotation(uint8 Rotation) { return Rotation%6 * 4 + Rotation/6; }
    GALAXYHAVENGAMEPLAY_API FQuat Orientation(uint8 Rotation);
    inline FQuat PlacementRotation(int32 Turns, const FQuat& Twist) { return Orientation(EncodeRotation(Turns))*Twist; }
    GALAXYHAVENGAMEPLAY_API FQuat Orientation(const FPieceState& Part);
    GALAXYHAVENGAMEPLAY_API FVector Extent(const FPiece& Part);
    GALAXYHAVENGAMEPLAY_API bool SetCenter(FPiece& Part, FVector LocalCenter);

    // 两个世界接点是平头的中心。支座法线只辅助定向，测量可超过单根毛坯长度。
    GALAXYHAVENGAMEPLAY_API bool MeasureSpan(FGHPartSpec& Spec, FQuat& WorldRotation, FVector Start, FVector End,
        FVector StartNormal, FVector EndNormal, FVector SideHint = FVector::ZeroVector);
    GALAXYHAVENGAMEPLAY_API bool Span(FPiece& Part, FVector Start, FVector End,
        FVector StartNormal, FVector EndNormal, FVector SideHint = FVector::ZeroVector);
    GALAXYHAVENGAMEPLAY_API bool Shorten(FPiece& Part, bool bCutStart, double NewLengthCm);
    // 仅在本地预览时收集本次选面的有效格点，不写入构件或网络请求。
    struct FSnapGuide
    {
        TArray<FVector> Points;
        FVector Selected = FVector::ZeroVector;
    };
    GALAXYHAVENGAMEPLAY_API bool SnapPoint(const FPiece& Host, FVector WorldPoint, FVector WorldNormal,
        FVector& OutWorld, FSnapGuide* Guide = nullptr);

    // 完整方材使用一个长方体。钻损后的碰撞、绘制和体积由剩余实体决定。
    GALAXYHAVENGAMEPLAY_API void Mesh(const FPartGeometry& Part, TArray<FVector>& Vertices, TArray<int32>& Indices);
    GALAXYHAVENGAMEPLAY_API double VolumeCm3(const FPartGeometry& Part);
    GALAXYHAVENGAMEPLAY_API FVector Centroid(const FPiece& Part);
    GALAXYHAVENGAMEPLAY_API bool Supports(const FPiece& Lower, const FPiece& Upper);
}
