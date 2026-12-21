#include "Building/GHBuildGeometry.h"

namespace GH::Building::Wall
{
    namespace
    {
        constexpr uint32 EdgeBits = (1u << OriginalColumns) - 1;
        static_assert(Geometry::BeamHeight == CoverRows * CellHeight && Geometry::Inset == CellWidth);

        bool Solid(const TArray<uint8>& Cells, int32 Cell)
        {
            return Cells.IsEmpty() ? Original(Cell) : Cells.IsValidIndex(Cell) && Cells[Cell];
        }

        // 按地基和层聚合，正方向为墙的未翻转局部 +Y。梁柱即使钻穿也保留遮挡直至移除。
        struct FEdges
        {
            uint32 Taken[4]{};
            uint8 Corner[4]{};
            uint8 Start[4]{};

            void Add(const FPiece& Part)
            {
                const int32 Side = Part.Slot % 4;
                if (Part.Kind == EPart::Beam) Taken[Side] |= EdgeBits & ~3u & ~(3u << (OriginalColumns - 2));
                else if (Part.Kind == EPart::Post)
                {
                    if (Part.Slot < 4)
                    {
                        Taken[Side] |= 3u << (OriginalColumns - 2);
                        Taken[(Side + 1) % 4] |= 3u;
                    }
                    else Taken[Side] |= 3u << (OriginalColumns / 2 - 1);
                }
                else if (Part.Kind == EPart::Wall)
                {
                    // 外角默认由前一墙末列收口。两侧的上扩实格和已破坏位置都优先于自动收口。
                    const int32 Last = Part.Rotation ? 0 : OriginalColumns - 1;
                    const int32 First = OriginalColumns - 1 - Last;
                    for (int32 Y = 0; Y < CoverRows; ++Y)
                    {
                        const auto Reserved = [&](int32 X)
                        {
                            return (Part.WallCoverCuts & (uint64(1) << (Y * OriginalColumns + X))) ||
                                Solid(Part.Cells, (OriginalRows + Y) * Columns + ChunkSize + X);
                        };
                        if (Reserved(Last) || Solid(Part.Cells, (OriginalRows - 1) * Columns + ChunkSize + Last))
                            Corner[Side] |= 1 << Y;
                        if (Reserved(First)) Start[Side] |= 1 << Y;
                    }
                }
            }

            uint64 Mask(const FPiece& Wall) const
            {
                const int32 S = Wall.Slot;
                uint64 Bits = 0;
                for (int32 Y = 0; Y < CoverRows; ++Y)
                {
                    uint32 Row = Taken[S];
                    if (Corner[(S + 3) % 4] & (1 << Y)) Row |= 1u;
                    if (Start[(S + 1) % 4] & (1 << Y)) Row |= 1u << (OriginalColumns - 1);
                    if (Wall.Rotation)
                    {
                        uint32 Flipped = 0;
                        for (int32 X = 0; X < OriginalColumns; ++X)
                            Flipped |= ((Row >> X) & 1u) << (OriginalColumns - 1 - X);
                        Row = Flipped;
                    }
                    Bits |= uint64(Row) << (Y * OriginalColumns);
                }
                return Bits | Wall.WallCoverCuts;
            }
        };

        bool IsEdge(const FPiece& P)
        {
            return P.Fixed() && P.Slot >= 0 &&
                (P.Kind == EPart::Post ? P.Slot < 8 : (P.Kind == EPart::Wall || P.Kind == EPart::Beam) && P.Slot < 4);
        }
    }

    uint64 CoverMask(TConstArrayView<FPiece> Pieces, const FPiece& Part)
    {
        if (Part.Kind != EPart::Wall || Part.Slot < 0 || Part.Slot >= 4) return 0;
        FEdges Edges;
        for (const auto& P : Pieces)
            if (P.FloorId == Part.FloorId && P.Level == Part.Level && IsEdge(P)) Edges.Add(P);
        return Edges.Mask(Part);
    }

    void RefreshCovers(TArray<FPiece>& Pieces, TArray<int32>* Changed)
    {
        // 第二次按索引顺序遍历，每面墙最多出现一次，无须逐次查重。
        if (Changed) Changed->Reset();
        const auto Key = [](const FPiece& P) { return FIntPoint(P.FloorId, P.Level); };
        TMap<FIntPoint,FEdges> Floors;
        for (const auto& P : Pieces)
            if (IsEdge(P)) Floors.FindOrAdd(Key(P)).Add(P);
        for (int32 I = 0; I < Pieces.Num(); ++I)
        {
            auto& P = Pieces[I];
            if (P.Kind != EPart::Wall || !IsEdge(P)) continue;
            const uint64 Mask = Floors.FindChecked(Key(P)).Mask(P);
            if (P.WallCover == Mask) continue;
            P.WallCover = Mask;
            if (Changed) Changed->Add(I);
        }
    }

    uint64 RealCover(const TArray<uint8>& Cells)
    {
        if (Cells.Num() != Count) return 0;
        uint64 Bits = 0;
        for (int32 Y = 0; Y < CoverRows; ++Y)
        for (int32 X = 0; X < OriginalColumns; ++X)
            if (Cells[(OriginalRows + Y) * Columns + ChunkSize + X])
                Bits |= uint64(1) << (Y * OriginalColumns + X);
        return Bits;
    }

    // 缺口只属于同列顶格，不能占用现存实格，也不能跟随已移除的顶格留在别片。
    uint64 CuttableCover(const TArray<uint8>& Cells)
    {
        uint64 Bits = 0;
        for (int32 X = 0; X < OriginalColumns; ++X)
        {
            if (!Solid(Cells, (OriginalRows - 1) * Columns + ChunkSize + X)) continue;
            for (int32 Y = 0; Y < CoverRows; ++Y)
                Bits |= uint64(1) << (Y * OriginalColumns + X);
        }
        return Bits & ~RealCover(Cells);
    }

    bool OwnsCover(const TArray<uint8>& Cells, uint64 Mask, int32 Cell)
    {
        const int32 X = Cell % Columns - ChunkSize;
        const int32 Y = Cell / Columns - OriginalRows;
        return X >= 0 && X < OriginalColumns && Y >= 0 && Y < CoverRows &&
            !(Mask & (uint64(1) << (Y * OriginalColumns + X))) &&
            Solid(Cells, (OriginalRows - 1) * Columns + X + ChunkSize) && !Solid(Cells, Cell);
    }

    TArray<FBoxPart> CoverBoxes(const TArray<uint8>& Cells, uint64 Mask)
    {
        TArray<uint8> Extra;
        for (int32 Y = 0; Y < CoverRows; ++Y)
        for (int32 X = 0; X < OriginalColumns; ++X)
        {
            const int32 I = (OriginalRows + Y) * Columns + ChunkSize + X;
            if (!OwnsCover(Cells, Mask, I)) continue;
            if (Extra.IsEmpty()) Extra.Init(0, Count);
            Extra[I] = 1;
        }
        return Extra.IsEmpty() ? TArray<FBoxPart>{} : Boxes(Extra);
    }

    TArray<FBoxPart> Boxes(const TArray<uint8>& Cells, uint64 Mask)
    {
        auto Result = Boxes(Cells);
        Result.Append(CoverBoxes(Cells, Mask));
        return Result;
    }
}
