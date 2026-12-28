#pragma once

#include "Building/GHPartShape.h"
#include "GameToolsSpace.h"
#include <gametools/building/rigid.hpp>

namespace GH::Building::Module
{
    // 朝向编号沿用游戏局部轴，整个放置过程统一使用厘米。
    inline gametools::building::RigidPose ReadPose(FVector Center, FQuat Facing)
    {
        return {Axes(Center),{Facing.X,Facing.Y,Facing.Z,Facing.W}};
    }

    EPlacement AlignFace(const FPiece& Host, FVector Point, FVector Normal,
        std::span<const gametools::building::PoseMember> Held, FIntPoint FaceOffset,
        bool bFreeAlign, FVector& Offset, FVector& Contact);
}
