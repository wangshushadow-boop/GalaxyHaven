#include "Building/GHBlockGeometry.h"

namespace GH::Building::Block
{
    namespace
    {
        bool Decode(TConstArrayView<uint8> Cells, TArray<uint8>& Grid, bool bOccupancyOnly = false)
        {
            if (Cells.IsEmpty() || Cells.Num() % 2 || Cells.Num() > 2 * Count) return false;
            Grid.Init(0, Count);
            for (int32 Offset = 0; Offset < Cells.Num(); Offset += 2)
            {
                const int32 I = KeyAt(Cells, Offset);
                const uint8 Material = MatAt(Cells, Offset);
                if (I >= Count || Grid[I] || (Material != Wood && Material != Stone)) return false;
                Grid[I] = bOccupancyOnly ? 1 : Material;
            }
            return true;
        }

        // 从未取走的格开始依次沿 X、Y、Z 扩展，整行或整层都匹配才接纳。
        // 提取外露面时锁住法线轴。下一格若恰好是 16 的倍数，留给下一块处理。
        Wall::FBoxPart Take(uint8* Grid, FIntVector First, int32 LockedAxis)
        {
            FIntVector Last = First;
            const uint8 Value = Grid[Index(First)];
            if (LockedAxis != 0)
                while (Last.X + 1 < Width / 2 && (Last.X + 1) % Side && Grid[Index(Last)+1] == Value)
                    ++Last.X;

            const auto RowMatches = [&](int32 Y, int32 Z)
            {
                const int32 Start = Index({First.X, Y, Z});
                for (int32 I = 0; I <= Last.X - First.X; ++I)
                    if (Grid[Start + I] != Value) return false;
                return true;
            };
            if (LockedAxis != 1)
                while (Last.Y + 1 < Height && (Last.Y + 1) % Side && RowMatches(Last.Y + 1, First.Z))
                    ++Last.Y;

            if (LockedAxis != 2)
                while (Last.Z + 1 < Width / 2 && (Last.Z + 1) % Side)
                {
                    int32 Y = First.Y;
                    while (Y <= Last.Y && RowMatches(Y, Last.Z + 1)) ++Y;
                    if (Y <= Last.Y) break;
                    ++Last.Z;
                }

            for (int32 Z = First.Z; Z <= Last.Z; ++Z)
            for (int32 Y = First.Y; Y <= Last.Y; ++Y)
                FMemory::Memzero(Grid + Index({First.X, Y, Z}), Last.X - First.X + 1);

            const FVector A = Center(First), B = Center(Last);
            return {(A+B) * .5, ((A-B).GetAbs() + FVector(Size)) * .5};
        }
    }

    FName VisualTag(int32 ChunkIndex)
    {
        static const FName Tags[] = {
            TEXT("HomeBlock0"), TEXT("HomeBlock1"), TEXT("HomeBlock2"), TEXT("HomeBlock3"),
            TEXT("HomeBlock4"), TEXT("HomeBlock5"), TEXT("HomeBlock6"), TEXT("HomeBlock7")
        };
        return ChunkIndex >= 0 && ChunkIndex < 8 ? Tags[ChunkIndex] : NAME_None;
    }

    uint8 DirtyChunks(TConstArrayView<uint8> Before, TConstArrayView<uint8> After, uint8* CollisionMask)
    {
        uint8 Visual = 0, Collision = 0;
        if (Before.Num() % 2 || After.Num() % 2)
        {
            if (CollisionMask) *CollisionMask = 255;
            return 255;
        }
        int32 A = 0, B = 0;
        while (A < Before.Num() || B < After.Num())
        {
            const int32 Old = A < Before.Num() ? KeyAt(Before,A) : MAX_int32;
            const int32 New = B < After.Num() ? KeyAt(After,B) : MAX_int32;
            const bool bSame = Old == New && MatAt(Before,A) == MatAt(After,B);
            if (Old <= New) A += 2;
            if (New <= Old) B += 2;
            if (bSame) continue;
            const FIntVector P = Coord(FMath::Min(Old,New));
            const int32 C = Chunk(P);
            Visual |= 1 << C;
            if (Old == New) continue;
            Collision |= 1 << C;
            // 跨分界面只翻转对应轴的位，不包含共享棱或角的对角块。
            if (P.X == -1 || P.X == 0) Visual |= 1 << (C ^ 1);
            if (P.Y == Side-1 || P.Y == Side) Visual |= 1 << (C ^ 2);
            if (P.Z == -1 || P.Z == 0) Visual |= 1 << (C ^ 4);
        }
        if (CollisionMask) *CollisionMask = Collision;
        return Visual;
    }

    TArray<Wall::FBoxPart> Boxes(TConstArrayView<uint8> Cells, uint8 Mask)
    {
        TArray<Wall::FBoxPart> Result;
        TArray<uint8> Grid;
        if (!Mask || !Decode(Cells, Grid, true)) return Result;
        for (int32 Offset = 0; Offset < Cells.Num(); Offset += 2)
        {
            const int32 I = KeyAt(Cells, Offset);
            if (!Grid[I]) continue;
            const FIntVector P = Coord(I);
            if (Mask & (1 << Chunk(P))) Result.Add(Take(Grid.GetData(), P, INDEX_NONE));
        }
        return Result;
    }

    void VisitFaces(TConstArrayView<uint8> Cells, FFaceVisitor Visit, uint8 ChunkMask)
    {
        TArray<uint8> Grid, Mask;
        if (!ChunkMask || !Decode(Cells, Grid)) return;
        // 保留未刷新块的材料用于剔除内面，只遍历待生成的实心格。
        TArray<int32> Selected;
        Selected.Reserve(Cells.Num() / 2);
        for (int32 Offset = 0; Offset < Cells.Num(); Offset += 2)
        {
            const int32 I = KeyAt(Cells, Offset);
            if (ChunkMask & (1 << Chunk(Coord(I)))) Selected.Add(I);
        }
        if (Selected.IsEmpty()) return;
        Mask.Init(0, Count);
        for (int32 Axis = 0; Axis < 3; ++Axis)
        for (int32 Sign : {-1,1})
        {
            // 先按完整片段剔除内面，再把本方向的外露面合并。每轮取完后 Mask 重新全空。
            for (int32 I : Selected)
            {
                FIntVector Neighbour = Coord(I);
                Neighbour[Axis] += Sign;
                if (!Contains(Neighbour) || !Grid[Index(Neighbour)]) Mask[I] = Grid[I];
            }
            for (int32 I : Selected)
            {
                if (!Mask[I]) continue;
                const FIntVector P = Coord(I);
                const auto Bounds = Take(Mask.GetData(), P, Axis);
                Visit(Bounds, (Axis+1)%3, Axis == 2 ? -Sign : Sign, Grid[I], Chunk(P));
            }
        }
    }
}
