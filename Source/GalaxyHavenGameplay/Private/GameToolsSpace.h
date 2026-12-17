#pragma once

#include "Math/Quat.h"
#include "Math/Vector.h"
#include <gametools/math/space.hpp>

namespace GalaxyHaven::GameToolsSpace
{
    // UE 的前、右、上为 +X、+Y、+Z，GameTools 为 -Z、+X、+Y。
    // 方向只换基，保留长度。只有位置需要在厘米与米之间转换。
    inline gametools::math::Vec3 ToGameToolsDirection(const FVector& Direction)
    {
        return {Direction.Y, Direction.Z, -Direction.X};
    }

    inline FVector ToUnrealDirection(const gametools::math::Vec3& Direction)
    {
        return FVector(-Direction.z, Direction.x, Direction.y);
    }

    inline constexpr double CentimetersPerMeter = 100.0;

    inline gametools::math::Vec3 ToGameToolsPosition(const FVector& Position)
    {
        return ToGameToolsDirection(Position / CentimetersPerMeter);
    }

    inline FVector ToUnrealPosition(const gametools::math::Vec3& Position)
    {
        return ToUnrealDirection(Position) * CentimetersPerMeter;
    }

    // 换基改变手性。四元数的虚部是轴向量，需在方向换基后再取反，实部不变。
    inline gametools::math::Quat ToGameToolsRotation(const FQuat& Rotation)
    {
        return {-Rotation.Y, -Rotation.Z, Rotation.X, Rotation.W};
    }

    inline FQuat ToUnrealRotation(const gametools::math::Quat& Rotation)
    {
        return FQuat(Rotation.z, -Rotation.x, -Rotation.y, Rotation.w);
    }
}
