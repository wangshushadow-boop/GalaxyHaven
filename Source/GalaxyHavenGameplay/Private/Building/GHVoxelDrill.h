#pragma once

#if WITH_DEV_AUTOMATION_TESTS
#include "Building/GHHomeBuilding.h"
#include "GameToolsSpace.h"
#include <optional>

namespace GH::Building::VoxelDrill
{
    bool Enabled();
    // 各端只用本地已发布的几何重建，对照摘要不进入协议。
    std::optional<FGHDrillShape> Repack(const FPartGeometry& Part);
    void Compare(const FPiece& Source, const Aabb& Cutter, const FPartGeometry& Candidate,
        bool bAccepted, double BoxMs);

    // 只允许修改本次对照副本。无现场为 -1，其余按接地、接面、断裂、拒绝分位记录。
    int32 CompareScene(const FPiece& Source, FPiece& Reference, FPiece& Rebuilt);
}
#endif
