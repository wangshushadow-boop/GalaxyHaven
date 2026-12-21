#include "Building/GHBlockGeometry.h"
#include "Building/GHBuildGeometry.h"

namespace GH::Building::Block
{
    namespace
    {
        // 逐段复用同一缓冲，空段不会进入遍历。跨段的邻格用完整格表复核。
        template<typename F>
        void VisitSections(TConstArrayView<uint8> Cells, bool bOccupancyOnly, F Visit)
        {
            if (!ValidEncoding(Cells)) return;
            TArray<uint8> Grid;
            for (int32 Start = 0; Start < Cells.Num();)
            {
                Grid.Init(0, SectionCells);
                const int32 Number = SectionOf(KeyAt(Cells,Start));
                int32 End = Start;
                while (End < Cells.Num() && SectionOf(KeyAt(Cells,End)) == Number)
                {
                    Grid[LocalIndex(KeyAt(Cells,End))] = bOccupancyOnly ? 1 : MatAt(Cells,End);
                    End += Stride;
                }
                Visit(Grid,Number,Start,End);
                Start = End;
            }
        }

        // 从未取走的格开始依次沿 X、Y、Z 扩展，整行或整层都匹配才接纳。
        // 提取外露面时锁住法线轴。下一格若恰好是 16 的倍数，留给下一块处理。
        Wall::FBoxPart Take(uint8* Grid, int64 Base, FIntVector First, int32 LockedAxis)
        {
            FIntVector Last = First;
            const uint8 Value = Grid[Index(First) - Base];
            if (LockedAxis != 0)
                while (Last.X + 1 < Width / 2 && (Last.X + 1) % Side && Grid[Index(Last) - Base + 1] == Value)
                    ++Last.X;

            const auto RowMatches = [&](int32 Y, int32 Z)
            {
                const int32 Start = LocalIndex(Index({First.X, Y, Z}));
                for (int32 I = 0; I <= Last.X - First.X; ++I)
                    if (Grid[Start + I] != Value) return false;
                return true;
            };
            if (LockedAxis != 1)
                while ((Last.Y + 1) % Side && RowMatches(Last.Y + 1, First.Z))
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
                FMemory::Memzero(Grid + (Index({First.X, Y, Z}) - Base), Last.X - First.X + 1);

            const FVector A = Center(First), B = Center(Last);
            return {(A+B) * .5, ((A-B).GetAbs() + FVector(Size)) * .5};
        }
    }

    bool TouchBase(const FPiece& Base, FIntVector Cell)
    {
        static_assert(Side * Size == Geometry::Storey);
        if (!Contains(Cell) || Cell.Y % Side || !Base.Fixed()) return false;
        if (Base.Kind == EPart::Foundation ? Cell.Y != 0 : !IsDeck(Base.Kind) || int64(Base.Level) + 1 != Cell.Y / Side)
            return false;
        if (!Base.Drill.Edited() && Base.Kind != EPart::StairDeck) return true;
        const auto Contact = Geometry::Turn(Center(Cell), 4 - Base.Rotation/6);
        // 支点为格底中心。承重和快照逐格复核，不为每个接触点重建整块楼板的碰撞数组。
        if (!Base.Drill.Edited())
            return Contact.X < Geometry::Entry || Contact.X > Geometry::Exit ||
                FMath::Abs(Contact.Y) > Geometry::RunWidth;
        const double Surface = Base.Extent().Z;
        return Base.Drill.Boxes.ContainsByPredicate([&](const FBox& Box)
        {
            return FMath::Abs(Box.Max.Z - Surface) < .01 &&
                Contact.X >= Box.Min.X && Contact.X <= Box.Max.X &&
                Contact.Y >= Box.Min.Y && Contact.Y <= Box.Max.Y;
        });
    }

    FName VisualTag(int32 ChunkIndex)
    {
        // 共用同一 FName 基名，实例序号错开负段，避免把每个高度写成全局新名字。
        return FName(TEXT("HomeBlock"),ChunkIndex + 4 * SectionLimit + 1);
    }

    TSet<int32> DirtyChunks(TConstArrayView<uint8> Before, TConstArrayView<uint8> After,
        TSet<int32>* CollisionMask)
    {
        TSet<int32> Visual, Collision;
        if (!ValidEncoding(Before) || !ValidEncoding(After))
        {
            if (CollisionMask) CollisionMask->Reset();
            return Visual;
        }
        int32 A = 0, B = 0;
        while (A < Before.Num() || B < After.Num())
        {
            const int64 Old = A < Before.Num() ? KeyAt(Before,A) : MAX_int64;
            const int64 New = B < After.Num() ? KeyAt(After,B) : MAX_int64;
            const bool bSame = Old == New && MatAt(Before,A) == MatAt(After,B);
            if (Old <= New) A += Stride;
            if (New <= Old) B += Stride;
            if (bSame) continue;
            const FIntVector P = Coord(FMath::Min(Old,New));
            const int32 C = Chunk(P);
            Visual.Add(C);
            if (Old == New) continue;
            Collision.Add(C);
            if (P.X == -1 || P.X == 0) Visual.Add(C ^ 1);
            if (P.Z == -1 || P.Z == 0) Visual.Add(C ^ 2);
            if (P.Y % Side == 0) Visual.Add(C - 4);
            if ((P.Y + 1) % Side == 0) Visual.Add(C + 4);
        }
        if (CollisionMask) *CollisionMask = MoveTemp(Collision);
        return Visual;
    }

    TArray<Wall::FBoxPart> Boxes(TConstArrayView<uint8> Cells, const TSet<int32>* Mask)
    {
        TArray<Wall::FBoxPart> Result;
        if (Mask && Mask->IsEmpty()) return Result;
        VisitSections(Cells,true,[&](TArray<uint8>& Grid, int32 Number, int32 Start, int32 End)
        {
            for (int32 Offset = Start; Offset < End; Offset += Stride)
            {
                const int64 I = KeyAt(Cells, Offset);
                if (!Grid[LocalIndex(I)]) continue;
                const FIntVector P = Coord(I);
                if (!Mask || Mask->Contains(Chunk(P)))
                    Result.Add(Take(Grid.GetData(), SectionStart(Number), P, INDEX_NONE));
            }
        });
        return Result;
    }

    void VisitFaces(TConstArrayView<uint8> Cells, FFaceVisitor Visit, const TSet<int32>* ChunkMask)
    {
        if (ChunkMask && ChunkMask->IsEmpty()) return;
        TArray<int32> Selected;
        TArray<uint8> Mask;
        Mask.Init(0,SectionCells);
        VisitSections(Cells,false,[&](const TArray<uint8>& Grid, int32 Number, int32 Start, int32 End)
        {
            Selected.Reset((End - Start) / Stride);
            for (int32 Offset = Start; Offset < End; Offset += Stride)
            {
                const int64 Key = KeyAt(Cells,Offset);
                if (!ChunkMask || ChunkMask->Contains(Chunk(Coord(Key)))) Selected.Add(LocalIndex(Key));
            }
            const int64 Base = SectionStart(Number);
            for (int32 Axis = 0; Axis < 3; ++Axis)
            for (int32 Sign : {-1,1})
            {
                for (int32 I : Selected)
                {
                    FIntVector Neighbour = Coord(Base + I);
                    Neighbour[Axis] += Sign;
                    if (Contains(Neighbour))
                    {
                        const int64 Adjacent = Index(Neighbour);
                        if (SectionOf(Adjacent) == Number ? Grid[LocalIndex(Adjacent)] : Find(Cells,Adjacent)) continue;
                    }
                    Mask[I] = Grid[I];
                }
                for (int32 I : Selected)
                {
                    if (!Mask[I]) continue;
                    const FIntVector P = Coord(Base + I);
                    const auto Bounds = Take(Mask.GetData(), Base, P, Axis);
                    Visit(Bounds, (Axis+1)%3, Axis == 2 ? -Sign : Sign, Grid[I], Chunk(P));
                }
            }
        });
    }
}
