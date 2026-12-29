#pragma once

#include "Building/GHPartShape.h"
#include <gametools/building/anchors.hpp>
#include <gametools/math/obb.hpp>

namespace GH::Building::Module::Solid
{
    // 完整方材为一个六面体，钻孔后只计算互不重叠的剩余盒。
    using FOutline = TArray<FVector,TInlineAllocator<8>>;
    using FFace = gametools::math::ConvexFace<FVector,FOutline>;
    using FObb = gametools::math::Obb<FVector,FOutline>;
    struct FCell
    {
        FObb Box;
        // 对应局部 -X、+X、-Y、+Y、-Z、+Z。零表示位于原材内部，贴合时按切面处理。
        std::array<int32,6> Sides{};
    };

    FCell Cell(const FBox& Stock, const FBox& Region, const FTransform* Into = nullptr);
    inline constexpr double Epsilon = 1.e-8;
    inline constexpr double MinAxisSquared = 1.e-16;
    void Clip(FOutline& Loop, const FVector& Normal, double Max, FOutline* Outside = nullptr);
    bool Intersects(const FPiece& A, const FPiece& B, double MinDepth = ContactToleranceCm);
    FVector FaceNormal(int32 Side);
    int32 FaceOf(FVector LocalNormal);
    std::optional<gametools::building::AnchorRow> Anchors(const FGHPartSpec& Spec, int32 Side);
    std::optional<gametools::building::AnchorRow> HostAnchors(const FPiece& Host, int32 Side, FVector Hit);
    std::optional<gametools::building::LocalPoint> NearestSeat(const FPiece& Host,
        const gametools::building::AnchorRow& Row, double Z);
    int32 PrimarySide(FVector Normal);
    bool RestrictDrill(FGHDrillShape& Shape, const FBox& Stock);
}

// 直接在方材的局部坐标中读写顶点，保留原单位、绕序和内联存储。
template<>
struct gametools::math::polygon_storage<GH::Building::Module::Solid::FOutline>
{
    using Ring = GH::Building::Module::Solid::FOutline;
    static int32 size(const Ring& Loop) { return Loop.Num(); }
    static void append(Ring& Loop, const FVector& Point) { Loop.Add(Point); }
};
