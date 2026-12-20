#include "Building/GHWall.h"
#include "Building/GHMaterialDamage.h"
#include <gametools/voxel/components.hpp>
#include <gametools/voxel/edit.hpp>

namespace GH::Building::Wall
{
    namespace V = gametools::voxel;

    // 体素区域只记录格号，前两轴分别对应墙面上的列、行，第三轴仅一层。
    static constexpr V::Region Region{{0, 0, 0}, {Columns, Rows, 1}};
    using FMaterials = std::array<V::MaterialId, Count>;

    bool Adds(EStroke Stroke)
    {
        return Stroke == EStroke::Patch || Stroke == EStroke::Line || Stroke == EStroke::Fill;
    }

    bool Original(int32 Index)
    {
        return Index >= 0 && Index < OriginalRows * Columns &&
            FMath::Abs(Index % Columns - Columns / 2) <= OriginalColumns / 2;
    }

    FVector CellCenter(int32 Index)
    {
        return FVector(0., (Index % Columns - Columns / 2) * CellWidth,
            (Index / Columns - OriginalRows / 2) * CellHeight);
    }

    static bool OnFoundation(int32 Index)
    {
        // 底行必须整格落在宽 400 厘米的地基上。
        return Index >= Columns / 2 - BaseRadius && Index <= Columns / 2 + BaseRadius;
    }

    static bool Read(const TArray<uint8>& Cells, FMaterials& Materials)
    {
        if (Cells.IsEmpty())
        {
            for (int32 I = 0; I < Count; ++I) Materials[I] = Original(I);
            return true;
        }
        if (Cells.Num() != Count) return false;
        for (int32 I = 0; I < Count; ++I)
        {
            if (Cells[I] > 1) return false;
            Materials[I] = Cells[I];
        }
        return true;
    }

    bool Valid(const TArray<uint8>& Cells)
    {
        if (Cells.IsEmpty()) return true;
        FMaterials Materials;
        if (!Read(Cells, Materials)) return false;
        const auto Parts = V::label_components(Region, Materials, V::RegionCoverage::Complete);
        return Parts.status == V::ComponentStatus::Success && Parts.sizes.size() == 1;
    }

    bool IsWhole(const TArray<uint8>& Cells)
    {
        if (Cells.IsEmpty()) return true;
        if (Cells.Num() != Count) return false;
        for (int32 I = 0; I < Count; ++I)
            if (Cells[I] != uint8(Original(I))) return false;
        return true;
    }

    bool Base(const TArray<uint8>& Cells)
    {
        if (Cells.IsEmpty()) return true;
        if (Cells.Num() != Count) return false;
        for (int32 I = 0; I < Columns; ++I)
            if (Cells[I] && OnFoundation(I)) return true;
        return false;
    }

    bool Top(const TArray<uint8>& Cells)
    {
        return Cells.IsEmpty() || (Cells.Num() == Count && Cells[(OriginalRows - 1) * Columns + Columns / 2]);
    }

    double Fraction(const TArray<uint8>& Cells)
    {
        if (Cells.IsEmpty()) return 1.;
        if (Cells.Num() != Count) return 0.;
        int32 Solid = 0;
        for (uint8 Cell : Cells) Solid += Cell;
        return double(Solid) / OriginalCount;
    }

    FVector Centroid(const TArray<uint8>& Cells)
    {
        FVector Sum = FVector::ZeroVector;
        if (Cells.Num() != Count) return Sum;
        int32 Solid = 0;
        for (int32 I = 0; I < Count; ++I)
        {
            if (!Cells[I]) continue;
            Sum += CellCenter(I);
            ++Solid;
        }
        return Solid ? Sum / double(Solid) : FVector::ZeroVector;
    }

    TArray<FBoxPart> Boxes(const TArray<uint8>& Cells)
    {
        if (Cells.IsEmpty())
            return {{FVector::ZeroVector, FVector(Thickness, OriginalColumns * CellWidth, OriginalRows * CellHeight) * .5}};
        if (Cells.Num() != Count) return {};

        // 从最靠左下的剩余实心格横向取连续段，向上合并能完整覆盖这段的行。
        TArray<FBoxPart> Result;
        auto Remaining = Cells;
        for (int32 I = 0; I < Count; ++I)
        {
            if (!Remaining[I]) continue;
            int32 Width = 1;
            while (I % Columns + Width < Columns && Remaining[I + Width]) ++Width;
            int32 Height = 0;
            for (int32 Start = I; Start < Count; Start += Columns)
            {
                int32 Filled = 0;
                while (Filled < Width && Remaining[Start + Filled]) ++Filled;
                if (Filled != Width) break;
                FMemory::Memzero(Remaining.GetData() + Start, Width);
                ++Height;
            }
            const int32 Last = I + (Height - 1) * Columns + Width - 1;
            Result.Add({(CellCenter(I) + CellCenter(Last)) * .5,
                FVector(Thickness, Width * CellWidth, Height * CellHeight) * .5});
        }
        return Result;
    }

    bool InBounds(FVector Point)
    {
        return !Point.ContainsNaN() && FMath::Abs(Point.Y) <= Columns * CellWidth * .5 &&
            Point.Z >= -OriginalRows * CellHeight * .5 && Point.Z <= (Rows - OriginalRows * .5) * CellHeight;
    }

    static FIntPoint Quantize(FVector Point)
    {
        // 内部公共边归向正方向的一格，最外边界仍属于末格。
        return FIntPoint(
            FMath::Clamp(FMath::FloorToInt(Point.Y / CellWidth + Columns * .5), 0, Columns - 1),
            FMath::Clamp(FMath::FloorToInt(Point.Z / CellHeight + OriginalRows * .5), 0, Rows - 1));
    }

    static void Line(FIntPoint A, FIntPoint B, std::vector<V::CellEdit>& Writes)
    {
        // 按格心连线穿过网格边的先后顺序，每步只跨一个面。先统一朝向，
        // 恰好穿过角点时先跨列，反拖仍经过相同的转角格。
        if (A.X > B.X) Swap(A, B);
        const int32 Width = B.X - A.X;
        const int32 Height = FMath::Abs(B.Y - A.Y);
        const int32 Step = B.Y < A.Y ? -1 : 1;
        Writes.reserve(Width + Height + 1);
        int32 X = 0, Y = 0;
        Writes.push_back({{A.X, A.Y, 0}, 1});
        while (X < Width || Y < Height)
        {
            // 比较下一个列边与行边对应的线段参数，交叉相乘避免浮点分歧。
            if ((2 * X + 1) * Height <= (2 * Y + 1) * Width) ++X;
            else ++Y;
            Writes.push_back({{A.X + X, A.Y + Y * Step, 0}, 1});
        }
    }

    static bool Apply(const TArray<uint8>& Before, FMaterials& Materials, const std::vector<V::CellEdit>& Writes,
        EStroke Stroke, TArray<uint8>* Changed, TArray<TArray<uint8>>& Components)
    {
        if (Writes.empty()) return false;
        const auto Delta = V::apply_edits(Region, Materials, Writes, ChunkSize);
        if (Delta.status != V::EditStatus::Success || Delta.changes.empty()) return false;
        const auto Parts = V::label_components(Region, Materials, V::RegionCoverage::Complete);
        if (Parts.status != V::ComponentStatus::Success) return false;
        if (Adds(Stroke))
        {
            // 铺设与填充允许从地基起建。补洞只沿现有片段生长。
            TArray<bool> Attached;
            Attached.Init(false, int32(Parts.sizes.size()));
            for (int32 I = 0; I < Count; ++I)
            {
                const bool bExisting = Before.IsEmpty() ? Original(I) : Before[I] != 0;
                if (Parts.labels[I] && (bExisting || (Stroke != EStroke::Patch && OnFoundation(I))))
                    Attached[int32(Parts.labels[I]) - 1] = true;
            }
            if (Attached.Contains(false)) return false;
        }

        if (Changed)
        {
            Changed->Init(0, Count);
            for (const auto& Change : Delta.changes)
                (*Changed)[int32(Change.cell[1] * Columns + Change.cell[0])] = 1;
        }
        Components.SetNum(int32(Parts.sizes.size()));
        for (auto& Part : Components) Part.Init(0, Count);
        for (int32 I = 0; I < Count; ++I)
            if (Parts.labels[I]) Components[int32(Parts.labels[I] - 1)][I] = 1;
        return true;
    }

    // 门洞从底行起算。窗洞跟随准星，靠边时整体平移，保留至少一格边框。
    static bool Stamp(const FMaterials& Materials, FIntPoint Aim, EOpening Opening, std::vector<V::CellEdit>& Writes)
    {
        if (!Original(Aim.Y * Columns + Aim.X)) return false;
        constexpr int32 Radius = 3;
        const bool bDoor = Opening == EOpening::Door || Opening == EOpening::Arch;
        const int32 HalfHeight = Opening == EOpening::Round ? Radius : 2;
        const int32 Mid = FMath::Clamp(Aim.X, ChunkSize + Radius + 1, Columns - ChunkSize - Radius - 2);
        const int32 Bottom = bDoor ? 0 : FMath::Clamp(Aim.Y - HalfHeight, 1, OriginalRows - 2 * HalfHeight - 2);
        const int32 Height = bDoor ? (Opening == EOpening::Arch ? 12 : 11) : 2 * HalfHeight + 1;
        for (int32 Y = 0; Y < Height; ++Y)
        for (int32 X = -Radius; X <= Radius; ++X)
        {
            // 以格心到圆心的距离判定。拱门仅裁掉上面两角。
            const int32 DY = bDoor ? FMath::Max(0, Y - (Height - Radius - 1)) : Y - Radius;
            if ((Opening == EOpening::Round || Opening == EOpening::Arch) &&
                4 * (X * X + DY * DY) > (2 * Radius + 1) * (2 * Radius + 1)) continue;
            if (!Materials[(Bottom + Y) * Columns + Mid + X]) return false;
            Writes.push_back({{Mid + X, Bottom + Y, 0}, 0});
        }
        return true;
    }

    bool InBrush(int32 Index, FVector From, FVector To)
    {
        constexpr double Radius = 55.;
        From.X = To.X = 0.;
        const FVector Point = CellCenter(Index);
        return FVector::DistSquared(Point, FMath::ClosestPointOnSegment(Point, From, To)) <= Radius * Radius;
    }

    bool Edit(const TArray<uint8>& Before, FVector From, FVector To, EStroke Stroke,
        TArray<uint8>& Changed, TArray<TArray<uint8>>& Components, EOpening Opening)
    {
        FMaterials Materials;
        if (!InBounds(From) || !InBounds(To) || !Read(Before, Materials)) return false;

        const V::MaterialId Material = Adds(Stroke);
        std::vector<V::CellEdit> Writes;
        if (Opening != EOpening::Free)
        {
            if (Opening > EOpening::Arch || Stroke != EStroke::Cut || !From.Equals(To, UE_SMALL_NUMBER) ||
                !Stamp(Materials, Quantize(From), Opening, Writes)) return false;
        }
        else if (Stroke == EStroke::Cut || Stroke == EStroke::Patch)
        {
            for (int32 I = 0; I < Count; ++I)
            {
                if (Materials[I] == Material || (Stroke == EStroke::Patch && !Original(I))) continue;
                if (InBrush(I, From, To))
                    Writes.push_back({{I % Columns, I / Columns, 0}, Material});
            }
        }
        else if (Stroke == EStroke::Line) Line(Quantize(From), Quantize(To), Writes);
        else if (Stroke == EStroke::Fill || Stroke == EStroke::Erase)
        {
            FIntPoint A = Quantize(From), B = Quantize(To);
            if (A.X > B.X) Swap(A.X, B.X);
            if (A.Y > B.Y) Swap(A.Y, B.Y);
            Writes.reserve((B.X - A.X + 1) * (B.Y - A.Y + 1));
            for (int32 Row = A.Y; Row <= B.Y; ++Row)
                for (int32 Col = A.X; Col <= B.X; ++Col)
                    Writes.push_back({{Col, Row, 0}, Material});
        }
        else return false;

        return Apply(Before, Materials, Writes, Stroke, &Changed, Components);
    }

    bool BlastCell(int32 Index, FVector Center, double LimitSquared)
    {
        const FVector Half = FVector(Thickness, CellWidth, CellHeight) * .5;
        return FBox::BuildAABB(CellCenter(Index), Half).ComputeSquaredDistanceToPoint(Center) <= LimitSquared;
    }

    bool Blast(const TArray<uint8>& Before, FVector Center, double Radius, const FWallMaterial& Profile,
        TArray<uint16>& Damage, bool& bCut, TArray<TArray<uint8>>& Components)
    {
        FMaterials Materials;
        const double Limit = Radius * Radius;
        if (Center.ContainsNaN() || Radius <= 0 || !FMath::IsFinite(Limit) || !Read(Before, Materials)) return false;
        if (Damage.IsEmpty()) Damage.Init(0, Count);
        std::vector<V::CellEdit> Writes;
        bool bHit = false;
        for (int32 I = 0; I < Count; ++I)
        {
            if (!Materials[I] || !BlastCell(I, Center, Limit)) continue;
            bHit = true;
            const int32 HP = ApplyMaterialDamage(Profile.MaxHP - Damage[I], WallBlastPower, Profile.BlastReduction);
            Damage[I] = HP ? uint16(Profile.MaxHP - HP) : 0;
            if (!HP) Writes.push_back({{I % Columns, I / Columns, 0}, 0});
        }
        bCut = !Writes.empty();
        return bCut ? Apply(Before, Materials, Writes, EStroke::Cut, nullptr, Components) : bHit;
    }
}
