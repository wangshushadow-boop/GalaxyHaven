#pragma once

#include "Building/GHConstruction.h"
#include "GameToolsSpace.h"
#include <gametools/building/rigid.hpp>

namespace GH::Building { class FBuildingGrid; }

namespace GH::Building::Module
{
    // 朝向编号沿用游戏局部轴，整个放置过程统一使用厘米。
    inline gametools::building::LocalRotation ReadRotation(FQuat Q)
    {
        return {Q.X,Q.Y,Q.Z,Q.W};
    }

    inline gametools::building::RigidPose ReadPose(FVector Center, FQuat Facing)
    {
        return {Axes(Center),ReadRotation(Facing)};
    }

    // 单件等价于只有一个成员的组合。各成员已应用整组旋转，求解只改变平移。
    struct FRigidPlacement
    {
        std::span<const gametools::building::PoseMember> Held;
        FQuat Rotation;
        const FGHGrip& Grip;
        TConstArrayView<FPiece> Scene;
        const FBuildingGrid* Grid;

        EPlacement OnFace(const FPiece& Host, FVector Point, FVector Normal,
            FVector& Offset, FGripFrame& Match) const;
        EPlacement OnGround(const FHitResult& Hit, TConstArrayView<FPiece> Parts, int32 Turns,
            FPiece& Pivot, FVector& Offset, FGripFrame& Match) const;
    };
}
