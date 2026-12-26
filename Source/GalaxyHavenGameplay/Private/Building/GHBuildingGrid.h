#pragma once

#include "Building/GHHomeBuilding.h"

namespace GH::Building
{
    // 现场索引只保存数组槽位。暂存场景只有在前缀完整保留现场时才能共用索引。
    class FBuildingGrid
    {
    public:
        int32 Num() const { return Slots.Num(); }
        void Reset(TConstArrayView<FPiece> Parts);
        void Update(TConstArrayView<FPiece> Parts, TConstArrayView<int32> ChangedIndices);

        // 按现场顺序返回可能相交的固定件，精确接触和复用仍由调用方判定。
        static void Visit(const FBuildingGrid* Grid, TConstArrayView<FPiece> Parts, const FBox& Region,
            TFunctionRef<void(const FPiece&)> Candidate);

        void ExpandFloors(TConstArrayView<FPiece> Parts, TSet<int32>& Roots, TArray<int32>& Indices) const;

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
            TArray<int32,TInlineAllocator<2>> Supports;
        };
        TArray<FSlot> Slots;
        TMap<FIntVector,TArray<int32>> Cells;
        TMap<int32,int32> Owners;
        TMultiMap<int32,int32> FloorMembers, Uppers;
    };
}
