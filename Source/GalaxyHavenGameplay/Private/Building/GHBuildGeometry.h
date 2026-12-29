#pragma once

#include "Building/GHHomeBuilding.h"

namespace GH::Building::Geometry
{
    inline constexpr double DrillStepCm = 5.;

    // 瞄准和切削都沿用碰撞组件的中心与半尺寸，保留临界舍入。
    inline FBox CollisionBounds(const FBox& Box)
    {
        return FBox::BuildAABB(Box.GetCenter(),Box.GetExtent());
    }

    // 在原材坐标系中放置指定形状，不复制接头、地锚及运行时状态。
    FPiece PlacedShape(const FPieceState& Source, FGHDrillShape Shape);
    // 对试算件按实际余料分片。主片留在原位，其余片追加到本次变更末尾。
    EPlacement Separate(const TArray<FPiece>& Parts, FPiece& Part, TArray<FPiece>& Added);
    // 固定结构查局部网格，移动组按组员查找。仅预览时只枚举真正受影响的原件。
    EPlacement PlanCut(const TArray<FPiece>& Parts, const FBuildingGrid* Grid, TConstArrayView<int32> Members,
        const FOpening& Cut, FStructureEdit* Out, TFunctionRef<EPlacement(const FPiece&)> Check);
    bool BlastHits(const FPiece& Part, FVector Center, double Radius);
    EPlacement BlastParts(const TArray<FPiece>& Parts, TConstArrayView<int32> Targets,
        FVector Center, double Radius, FStructureEdit& Edit);
    // 按现场顺序收集槽位。无需清单时只精查到首次命中。
    bool FindSolidTargets(const FBuildingGrid* Grid, TConstArrayView<FPiece> Parts,
        FVector Center, double Radius, TArray<int32>* Indices);
}
