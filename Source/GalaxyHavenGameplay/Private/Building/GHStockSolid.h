#pragma once

#include "Building/GHPartShape.h"
#include <gametools/math/polygon.hpp>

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
    using FCell = TArray<FFace,TInlineAllocator<6>>;
    using FGrid = TArray<FVector,TInlineAllocator<24>>;

    FBox Bounds(const FGHPartSpec& Spec);
    FOutline Rectangle(const FBox& Region, int32 Side);
    FCell Cell(const FGHPartSpec& Spec, const FBox& Region);
    inline constexpr double Epsilon = 1.e-8;
    void Clip(FOutline& Loop, const FVector& Normal, double Max, FOutline* Outside = nullptr);
    void Transform(FCell& Faces, const FTransform& Pose);
    bool CellOverlap(const FCell& A, const FCell& B);
    bool Intersects(const FPiece& A, const FPiece& B);
    bool Contains(const FPiece& Part, const FVector& Local);
    void Anchors(const FGHPartSpec& Spec, int32 Side, FGrid& Result);
    FVector FaceNormal(int32 Side);
    int32 FaceOf(FVector LocalNormal);
    int32 PrimarySide(FVector Normal);
    bool RestrictDrill(FPartGeometry& Part);
}

// 直接在方材的局部坐标中读写顶点，保留原单位、绕序和内联存储。
template<>
struct gametools::math::polygon_storage<GH::Building::Module::Solid::FOutline>
{
    using Ring = GH::Building::Module::Solid::FOutline;
    static int32 size(const Ring& Loop) { return Loop.Num(); }
    static void append(Ring& Loop, const FVector& Point) { Loop.Add(Point); }
};
