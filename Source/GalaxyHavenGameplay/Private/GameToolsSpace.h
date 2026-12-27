#pragma once

#include "Math/Box.h"
#include "Math/Vector.h"
#include <gametools/math/aabb_index.hpp>
#include <gametools/math/geometry.hpp>

// 相交和距离只在同一个空间中比较，保留输入的轴序和单位，避免换算改变临界命中。
namespace GH
{
    using gametools::math::Aabb;
    using gametools::math::AabbIndex;

    inline std::array<double,3> Axes(const FVector& V) { return {V.X,V.Y,V.Z}; }
    inline Aabb ToAabb(const FBox& Box)
    {
        // ForceInit 的坐标全为零，但它不代表原点处的有效点盒。
        return Box.IsValid ? Aabb{Axes(Box.Min),Axes(Box.Max)} : Aabb{{1,1,1},{}};
    }

    inline FBox ToBox(const std::optional<Aabb>& Box)
    {
        if (!Box) return FBox(ForceInit);
        return FBox(FVector(Box->min[0],Box->min[1],Box->min[2]),
                    FVector(Box->max[0],Box->max[1],Box->max[2]));
    }
}
