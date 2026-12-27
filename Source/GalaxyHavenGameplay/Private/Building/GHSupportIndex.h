#pragma once

#include "Building/GHHomeBuilding.h"

namespace gametools::destruction { class StructureSolver; struct CollapsePlan; }

namespace GH::Building
{
    class FBuildingGrid;

    // 按现场槽位读取，第一次写入旧件时才复制。新件紧接现场末尾，提交前不占用现场槽位。
    struct FStockModel
    {
        const TArray<FPiece>& Scene;
        FStructureEdit& Edit;
        TMap<int32,int32> Rows;

        const FPiece& operator[](int32 Slot) const;
        FPiece& Write(int32 Slot);
        bool Prepare(const FBuildingGrid& Grid);
        bool Relink(const FBuildingGrid& Grid);
        void Order(TConstArrayView<int32> Members, TArray<TArray<int32>>& Groups);
    };

    // 无世界的连续试算可借用求解器。需要逐轮对照时直接取回完整计划。
    struct FStockAnalysis
    {
        gametools::destruction::StructureSolver* Solver = nullptr;
        gametools::destruction::CollapsePlan* Plan = nullptr;
    };

    // 成功后变更按现场槽排序，组员是变更数组的下标。
    bool PrepareStock(const TArray<FPiece>& Scene, const FBuildingGrid* Grid, FStructureEdit& Edit,
        FLoadRules Rules, TArray<TArray<int32>>& Groups, FStockAnalysis Analysis = {});

    // 只修改试算副本。旧引用与新包围范围共同决定要复核的邻域，调用者再统一发布。
    bool RebuildContacts(TArray<FPiece>& Model, TConstArrayView<int32> ChangedIds, TArray<int32>& UpdatedIndices,
        bool bRejectDuplicate = false);

    // 只对所选影响域结算。成功后更新暂存图的断边、地锚和新脱落组。
    bool EvaluateStock(TArray<FPiece>& Pending, const TArray<int32>& Members, FLoadRules Rules,
        TArray<TArray<int32>>& OutGroups, TArray<int32>& Changed);
}
