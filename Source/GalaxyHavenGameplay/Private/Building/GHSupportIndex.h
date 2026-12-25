#pragma once

#include "Building/GHHomeBuilding.h"

namespace GH::Building
{
    // 仅本次试算持有的索引。拼装件按接点编号查找，旧式梁板按同层和杆顶标高查找。
    // 返回调用方给定的数组下标，按原顺序分载。失效和本轮试拆的接点由求解器筛除。
    class FSupportIndex
    {
    public:
        using FIndices = TArray<int32,TInlineAllocator<8>>;
        void Add(const FPiece& Part, int32 Index);
        int32 Find(int32 Id) const;
        FIndices Gather(const FPiece& Upper) const;

    private:
        TMap<int32,int32> ById;
        TMultiMap<FIntPoint,int32> Layers;
        TMultiMap<int32,int32> Surfaces;
        TArray<const FPiece*> Parts;
    };
}
