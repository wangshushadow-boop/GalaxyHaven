#pragma once

#include "Building/GHAssemblyGroups.h"
#include "GameToolsSpace.h"

namespace GH::Building::Blueprint
{
    // 按首件平移到局部原点，保留世界轴。只缓存前序候选，精确接面由本次施工决定。
    struct FNeighborhood
    {
        explicit FNeighborhood(std::vector<Aabb>&& Bounds);
        AabbIndex Index;
        TArray<int32> Ends, Pairs;
        SIZE_T Bytes() const;
        bool Covers(TConstArrayView<FBox> Boxes, FVector Origin) const;
        TConstArrayView<int32> Previous(int32 I, std::vector<int32>& Scratch) const;
    };

    // 仅从客户端编码或专服解码验证通过的快照构造。索引不引用可编辑的蓝图。
    struct FLayout
    {
        explicit FLayout(FBlueprintDesign&& Source);
        const FBlueprintDesign Design;
        FVector DragSize;
        int32 BoxCount = 0;
        std::optional<Assembly::Rules::AssemblyIndex> Groups;
        struct FMember { FTransform Pose; FVector Half; };
        TArray<FMember> Members;
        SIZE_T Bytes = 0;
        SIZE_T SpatialBudget = 0;
        TOptional<FNeighborhood> Nearby;
        bool bMirrored = false;

        SIZE_T SpatialBytes() const { return Nearby ? Nearby->Bytes() : 0; }
        const FNeighborhood* Neighbors(TConstArrayView<FPiece> Parts, bool bMirror, TArray<FBox>& Boxes);
    };
}
