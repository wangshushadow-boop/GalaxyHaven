#pragma once

#include "Building/GHHomeBuilding.h"

namespace GH::Building
{
    // 只修改试算副本。旧引用与新包围范围共同决定要复核的邻域，调用者再统一发布。
    bool RebuildContacts(TArray<FPiece>& Model, TConstArrayView<int32> ChangedIds, TArray<int32>& UpdatedIndices,
        bool bRejectDuplicate = false);

    // 只对所选影响域结算。成功后更新暂存图的断边、地锚和新脱落组。
    bool EvaluateStock(TArray<FPiece>& Pending, const TArray<int32>& Members, FLoadRules Rules,
        TArray<TArray<int32>>& OutGroups, TArray<int32>& Changed);
    bool EvaluateStock(TArray<FPiece>& Pending, int32 FloorId, FLoadRules Rules,
        TArray<TArray<int32>>& OutGroups, TArray<int32>& Changed);

    class FSupportIndex
    {
    public:
        using FIndices = TArray<int32,TInlineAllocator<8>>;
        void Add(const FPiece& Part, int32 Index);
        int32 Find(int32 Id) const;
        FIndices Gather(const FPiece& Upper) const;
#if WITH_DEV_AUTOMATION_TESTS
        SIZE_T GetAllocatedSize() const { return ById.GetAllocatedSize()+Parts.GetAllocatedSize(); }
#endif
    private:
        TMap<int32,int32> ById;
        TArray<const FPiece*> Parts;
    };
}
