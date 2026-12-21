#pragma once

#include "Building/GHBlockTypes.h"
#include "Building/GHWall.h"

namespace GH::Building::Block
{
    // 每个垂直段沿 X/Z 在原点各拆两块，块号可为负。
    GALAXYHAVENGAMEPLAY_API bool TouchBase(const FPiece& Base, FIntVector Cell);
    inline int32 Chunk(FIntVector P)
    {
        return (P.X >= 0 ? 1 : 0) | (P.Z >= 0 ? 2 : 0) | (Section(P.Y) * 4);
    }
    GALAXYHAVENGAMEPLAY_API FName VisualTag(int32 ChunkIndex);
    // 有序格表中增删格时连同跨面的邻块刷新，换料只重建本块外观。碰撞只更新占位变化的块。
    GALAXYHAVENGAMEPLAY_API TSet<int32> DirtyChunks(TConstArrayView<uint8> Before, TConstArrayView<uint8> After,
        TSet<int32>* CollisionMask = nullptr);

    // 只合并同一块内的实心格。盒子可跨材质，用地基局部坐标和厘米表示。
    GALAXYHAVENGAMEPLAY_API TArray<Wall::FBoxPart> Boxes(TConstArrayView<uint8> Cells, const TSet<int32>* Mask = nullptr);

    // 同材质的共面外露面用一格厚的长方体和朝向指定。朝向已转为 UE 局部轴。
    // 传入完整连通片，块界两侧互相遮挡。输入格式非法时不输出任何面。
    using FFaceVisitor = TFunctionRef<void(const Wall::FBoxPart& Bounds, int32 Axis, int32 Sign, uint8 Material, int32 ChunkIndex)>;
    GALAXYHAVENGAMEPLAY_API void VisitFaces(TConstArrayView<uint8> Cells, FFaceVisitor Visit, const TSet<int32>* Mask = nullptr);
}
