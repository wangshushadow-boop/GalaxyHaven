#pragma once

#include "Building/GHBuildingLoad.h"
#include "Building/GHSupportIndex.h"

namespace GH::Building
{
    // 把稀疏修改覆盖到独立对照模型，保留现场槽位用于后续命中和整图求解。
    inline TArray<FPiece> AppliedEdit(TArray<FPiece> Parts, const FStructureEdit& Edit)
    {
        for (int32 I = 0; I < Edit.Changed.Num(); ++I)
            Parts[Edit.Changed[I]] = Edit.Pending[I];
        return Parts;
    }

    // 测试在副本上调用正式结算，只比较指定基准关联的脱落组。
    inline TArray<TArray<int32>> DetachedGroups(TArray<FPiece> Parts, int32 FloorId)
    {
        TSet<int32> Roots{FloorId};
        const auto Members = Load::Members(Roots,Parts,nullptr);
        TArray<TArray<int32>> Groups;
        TArray<int32> Changed;
        EvaluateStock(Parts,Members,{},Groups,Changed);
        return Groups;
    }
}
