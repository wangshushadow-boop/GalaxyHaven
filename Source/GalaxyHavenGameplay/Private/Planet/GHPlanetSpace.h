#pragma once

#include "CoreMinimal.h"
#include <gametools/planet/grid.hpp>
#include <cmath>

namespace GH::Planet
{
    // 星心局部米制坐标。UE 的前、右、上分别映射到 GameTools 的 -Z、+X、+Y。
    using FPointM = gametools::planet::Point;

    // 仅共享只读单位球拓扑。地貌、气候和采样数据仍归各星球所有。
    template<unsigned Level>
    const gametools::planet::SphereGrid& PlanetGrid()
    {
        static_assert(Level <= gametools::planet::SphereGrid::max_subdivisions);
        static const auto Grid = gametools::planet::SphereGrid::build(Level);
        return *Grid;
    }

    inline FPointM ToPointM(FVector P) { return {P.Y, P.Z, -P.X}; }
    inline FVector FromPointM(FPointM P) { return {-P[2], P[0], P[1]}; }

    // 天然采样与地标摘要共用毫米精度，正负半毫米均向远离零的方向取整。
    inline double QuantizeM(double Meters) { return std::round(Meters * 1000.) / 1000.; }

    inline FBox FromBoundsM(FPointM Min, FPointM Max)
    {
        return FBox(FVector(-Max[2], Min[0], Min[1]), FVector(-Min[2], Max[0], Max[1]));
    }

    // 一米格的体对角线略小于 1.75 米。天然洞穴和施工共用相同插值带。
    inline constexpr double BrushBandM = 1.75;

    inline TArray<FIntVector> SortedChunks(const TSet<FIntVector>& Keys)
    {
        auto Result = Keys.Array();
        Result.Sort([](const FIntVector& A, const FIntVector& B)
        {
            if (A.Z != B.Z) return A.Z < B.Z;
            if (A.Y != B.Y) return A.Y < B.Y;
            return A.X < B.X;
        });
        return Result;
    }
}
