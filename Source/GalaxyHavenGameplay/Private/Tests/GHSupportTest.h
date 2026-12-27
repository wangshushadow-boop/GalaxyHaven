#pragma once

#include "Building/GHBuildingLoad.h"
#include "Building/GHSupportIndex.h"

namespace GH::Building
{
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
