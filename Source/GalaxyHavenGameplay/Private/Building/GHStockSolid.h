#pragma once

#include "Building/GHPartShape.h"

namespace GH::Building::Module::Solid
{
    // 完整方材为一个六面体，钻孔后只计算互不重叠的剩余盒。
    using FOutline = TArray<FVector,TInlineAllocator<8>>;
    struct FFace
    {
        FVector Normal;
        FOutline Loop; // 从外向内看，按右手定则排列
        int32 Side;    // 原方材局部面的 ±1、±2、±3。钻孔新面不产生装配格点。
    };
    using FCell = TArray<FFace,TInlineAllocator<8>>;
    using FGrid = TArray<FVector,TInlineAllocator<24>>;

    FBox Bounds(const FGHPartSpec& Spec);
    FOutline Rectangle(const FBox& Region, int32 Side);
    FCell Cell(const FGHPartSpec& Spec, const FBox& Region);
    void Clip(FOutline& Loop, const FVector& Normal, double Max);
    void Transform(FCell& Faces, const FTransform& Pose);
    bool CellOverlap(const FCell& A, const FCell& B);
    bool Intersects(const FPiece& A, const FPiece& B);
    bool Contains(const FPiece& Part, const FVector& Local);
    double DistanceSquared(const FPiece& Part, const FVector& Local);
    void Anchors(const FGHPartSpec& Spec, int32 Side, FGrid& Result);
    FVector FaceNormal(const FGHPartSpec& Spec, int32 Side);
    int32 FaceOf(const FGHPartSpec& Spec, FVector LocalNormal);
    int32 PrimarySide(FVector Normal);
    bool RestrictDrill(FPiece& Part);
}
