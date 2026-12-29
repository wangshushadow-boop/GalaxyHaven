#pragma once

#include "Building/GHHomeBuilding.h"
#include "GameToolsSpace.h"
#include <optional>
#include <span>
#include <gametools/voxel/boxes.hpp>

namespace GH::Building::VoxelDrill
{
    inline constexpr int32 Width = 4, MaxLength = 80; // 最大方材 20 × 20 × 400 cm。
    inline constexpr size_t MaxCells = Width*Width*MaxLength;
    bool Project(const FVector& Origin, const FBox& Box, gametools::voxel::Region& Out);
    FBox Restore(const FVector& Origin, const gametools::voxel::Region& Box);

    // 只有无法精确落格时才交回连续盒差集。
    std::optional<EPlacement> Cut(const FPartGeometry& Source, std::span<const Aabb> Cutters, FGHDrillShape& Out);

#if WITH_DEV_AUTOMATION_TESTS
    bool Enabled();
    // 各端只用本地已发布的几何重建，对照摘要不进入协议。
    std::optional<FGHDrillShape> Repack(const FPartGeometry& Part);
    void Compare(const FPiece& Source, const Aabb& Cutter, const FPartGeometry& Candidate,
        bool bAccepted, double BoxMs);

    // 只允许修改本次对照副本。无现场为 -1，其余按接地、接面、断裂、拒绝分位记录。
    int32 CompareScene(const FPiece& Source, FPiece& Reference, FPiece& Rebuilt);
#endif
}
