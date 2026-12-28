#pragma once

#include "Building/GHHomeBuilding.h"

namespace GH::Building
{
    struct FPendingParts;

    // 每份索引只保存自身数组的槽位。拖建按现场、已接受成员的顺序查询两份索引。
    class FBuildingGrid
    {
    public:
        int32 Num() const { return Slots.Num(); }
        const FBox& Bounds() const { return FixedBounds; }
        int32 FindSlot(int32 Id) const { return ById.FindRef(Id,INDEX_NONE); }
        void Reset(TConstArrayView<FPiece> Parts);
        void Update(TConstArrayView<FPiece> Parts, TConstArrayView<int32> ChangedIndices);
        void CollectUppers(int32 Id, TSet<int32>& Indices) const;
        void CollectCells(const FBox& Region, TSet<FIntVector>& Visited, TSet<int32>& Indices) const;
        bool AllOnFloor(int32 Floor, TFunctionRef<bool(int32)> Accept) const;

        // 按现场顺序返回可能相交的固定件，精确接触和复用仍由调用方判定。
        static void Visit(const FBuildingGrid* Grid, TConstArrayView<FPiece> Parts, const FBox& Region,
            TFunctionRef<void(const FPiece&)> Candidate, const FPendingParts* Accepted = nullptr);
        static bool OccupiedAt(const FBuildingGrid* Grid, TConstArrayView<FPiece> Parts, FVector Point, int32 IgnoreId);

        void ExpandFloors(TConstArrayView<FPiece> Parts, TSet<int32>& Roots, TArray<int32>& Indices,
            const FPendingParts* Accepted = nullptr) const;

    private:
        struct FRange
        {
            FIntVector Min = FIntVector(0);
            FIntVector Max = FIntVector(-1);
            bool operator==(const FRange&) const = default;
        };
        struct FSlot
        {
            FRange Region;
            int32 Floor = INDEX_NONE;
            bool bFixed = false;
            TArray<int32,TInlineAllocator<2>> Supports;
        };
        // 覆盖未加载碰撞的固定件。拆除时允许保守偏大，重建索引时收紧。
        FBox FixedBounds{ForceInit};
        TArray<FSlot> Slots;
        TMap<FIntVector,TArray<int32>> Cells;
        TMap<int32,int32> ById;
        TMultiMap<int32,int32> FloorMembers, Uppers, FormerUppers;
        // 固定件及仍被固定上件引用的下件。换基准校验另查完整的 FloorMembers。
        TMap<int32,TSet<int32>> LoadMembers;
    };

    // 只收已校验并报价的新增件，支点来自固定件。追加可移动数组数据，每组都重新取件。
    struct FPendingParts
    {
        const TArray<FPiece>& Parts;
        FBuildingGrid Grid;
    };
}
