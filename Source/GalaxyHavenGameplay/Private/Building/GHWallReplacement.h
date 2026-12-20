#pragma once

#include "Building/GHHomeBuilding.h"
#include "Building/GHWallCatalog.h"

namespace GH::Building
{
    // 只接受未编辑过的静态木整墙。成功时用新 ID 占原槽，邻件不换号。
    EPlacement PlanWallReplacement(const TArray<FPiece>& Pieces, int32 TargetId, bool bDoor,
        FPiece& Preview, FWallEdit* Edit = nullptr, FLoadRules Rules = {},
        EGHWallSurface Surface = EGHWallSurface::Stone, int32 DefinitionId = DefaultStoneWall);
}
