#pragma once

#include "Math/Box.h"
#include "Math/Quat.h"
#include "Math/Vector.h"
#include <gametools/math/aabb_index.hpp>
#include <gametools/math/geometry.hpp>
#include <gametools/math/rotation.hpp>

// 相交和距离只在同一个空间中比较，保留输入的轴序和单位，避免换算改变临界命中。
namespace GH
{
    using gametools::math::Aabb;
    using gametools::math::AabbIndex;

    inline std::array<double,3> Axes(const FVector& V) { return {V.X,V.Y,V.Z}; }
    inline FVector FromAxes(const std::array<double,3>& V) { return FVector(V[0],V[1],V[2]); }
    inline gametools::math::Quat ToMath(const FQuat& Q) { return {Q.X,Q.Y,Q.Z,Q.W}; }
    inline FQuat ToRotation(const gametools::math::Quat& Q) { return FQuat(Q.x,Q.y,Q.z,Q.w); }
    inline Aabb ToAabb(const FBox& Box)
    {
        // ForceInit 的坐标全为零，但它不代表原点处的有效点盒。
        return Box.IsValid ? Aabb{Axes(Box.Min),Axes(Box.Max)} : Aabb{{1,1,1},{}};
    }

    inline FBox ToBox(const std::optional<Aabb>& Box)
    {
        if (!Box) return FBox(ForceInit);
        return FBox(FromAxes(Box->min),FromAxes(Box->max));
    }
}
