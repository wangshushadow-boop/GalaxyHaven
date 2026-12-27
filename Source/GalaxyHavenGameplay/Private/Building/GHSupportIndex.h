#pragma once

#include "Building/GHHomeBuilding.h"

namespace gametools::destruction { struct CollapsePlan; }

namespace GH::Building
{
    class FBuildingGrid;
    struct FJointCache;

    // 试算槽位依次指向现场、已报价成员和本组。首写才复制，报价或重试前销毁视图。
    struct FStockModel
    {
        const TArray<FPiece>& Scene;
        FStructureEdit& Edit;
        TMap<int32,int32> Rows;
        TConstArrayView<FPiece> Accepted{};
        TConstArrayView<FPiece> Added{};

        const FPiece& Source(int32 Slot) const;
        const FPiece& operator[](int32 Slot) const;
        FPiece& Write(int32 Slot);
        bool Prepare(const FBuildingGrid& Grid);
        bool Relink(const FBuildingGrid& Grid);
        bool Relink(TConstArrayView<int32> Slots);
        EPlacement Inspect(TConstArrayView<int32> Members, FLoadRules Rules, int32& Problem,
            TSet<int32>* Unsupported = nullptr) const;
        void Order(TConstArrayView<int32> Members, TArray<TArray<int32>>& Groups);
    };

    // 无世界的连续试算可借用与现场相同的接头缓存和求解器。
    struct FStockAnalysis
    {
        FJointCache* Cache = nullptr;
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
