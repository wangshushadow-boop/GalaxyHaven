#pragma once

#include "CoreMinimal.h"

namespace GH
{
    // 坐标和边长使用相同单位。每点只归属于一个半开格，负坐标也向下取整。
    inline FIntVector CellAt(FVector P, double Edge = 1.)
    {
        return {FMath::FloorToInt32(P.X / Edge), FMath::FloorToInt32(P.Y / Edge), FMath::FloorToInt32(P.Z / Edge)};
    }

    // 闭区间，X 轴优先。地形样本和建造索引依赖稳定的访问顺序。
    inline void VisitCells(FIntVector Min, FIntVector Max, auto Visit)
    {
        for (int64 Z = Min.Z; Z <= Max.Z; ++Z)
        for (int64 Y = Min.Y; Y <= Max.Y; ++Y)
        for (int64 X = Min.X; X <= Max.X; ++X)
            Visit(FIntVector(int32(X), int32(Y), int32(Z)));
    }

    // 查当前格和相邻的 26 格。候选点的距离边界由调用方决定。
    inline bool AnyNeighbor(const TMultiMap<FIntVector, FVector>& Points, FIntVector Cell, auto Matches)
    {
        if (Points.IsEmpty()) return false;
        for (int32 Z = -1; Z <= 1; ++Z)
        for (int32 Y = -1; Y <= 1; ++Y)
        for (int32 X = -1; X <= 1; ++X)
        {
            const FIntVector Neighbor = Cell + FIntVector(X,Y,Z);
            for (auto It = Points.CreateConstKeyIterator(Neighbor); It; ++It)
                if (Matches(It.Value())) return true;
        }
        return false;
    }
}
