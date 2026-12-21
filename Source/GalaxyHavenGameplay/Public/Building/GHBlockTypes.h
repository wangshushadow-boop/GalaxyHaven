#pragma once

#include "CoreMinimal.h"
#include "Misc/ByteSwap.h"

namespace GH::Building::Block
{
    // 地基顶面中心为格线原点，格坐标右手系 Y 向上，UE 局部位置按厘米计算。
    constexpr int32 Width = 20, Side = 16, Slice = Width * Width, SectionCells = Side * Slice;
    constexpr int32 Stride = sizeof(int64) + 1;
    // 这是单次读写预算。位置范围由局部厘米坐标表示能力决定。
    constexpr int32 MaxStroke = 512, MaxCells = 262144;
    constexpr int32 SectionBits = 13, SectionPitch = 1 << SectionBits; // 各段保留非法尾码，可检测损坏地址，-1 不指向实体。
    constexpr int32 SectionLimit = MAX_int32 / 320;
    static_assert(SectionCells < SectionPitch);
    constexpr double Size = 20.;
    constexpr uint8 Wood = 1, Stone = 2, Iron = 3, Copper = 4;
    constexpr bool IsSolidMaterial(uint8 Material) { return Material >= Wood && Material <= Copper; }
    enum class ETool : uint8 { Place, Line, Fill, Erase, Replace, Repair, Shoot, Shell };
    constexpr bool IsShot(ETool Tool) { return Tool == ETool::Shoot || Tool == ETool::Shell; }

    // 段号向下取整，段内行始终非负。地基和所在水平区块由 FPiece 持有。
    inline int32 Section(int32 Y) { return Y / Side - int32(Y % Side < 0); }
    inline int64 SectionStart(int32 Number) { return int64(Number) * SectionPitch; }
    inline int32 SectionOf(int64 Key) { return int32(Key >> SectionBits); }
    inline int32 LocalIndex(int64 Key) { return int32(Key & (SectionPitch - 1)); }
    inline bool ValidSection(int32 Number) { return Number >= -SectionLimit && Number < SectionLimit; }
    inline bool ValidIndex(int64 Key)
    {
        return Key >= SectionStart(-SectionLimit) && Key < SectionStart(SectionLimit) &&
            LocalIndex(Key) < SectionCells;
    }
    inline bool Contains(FIntVector P)
    {
        return P.X >= -Width/2 && P.X < Width/2 && P.Z >= -Width/2 && P.Z < Width/2 &&
            ValidSection(Section(P.Y));
    }
    inline int64 Index(FIntVector P)
    {
        const int32 Number = Section(P.Y);
        return SectionStart(Number) + (P.Y - Number * Side) * Slice + (P.Z + Width/2) * Width + P.X + Width/2;
    }
    inline FIntVector Coord(int64 Key)
    {
        const int32 I = LocalIndex(Key);
        return {I % Width - Width/2, SectionOf(Key)*Side + I / Slice, I / Width % Width - Width/2};
    }
    inline FVector Center(FIntVector P) { return FVector(-P.Z - .5, P.X + .5, P.Y + .5) * Size; }

    // 内存中只保留实心格，格号为小端有符号整数。线上按段另行编码。
    inline int64 KeyAt(TConstArrayView<uint8> Cells, int32 Offset)
    {
        int64 Value;
        FMemory::Memcpy(&Value, Cells.GetData() + Offset, sizeof(Value));
        return INTEL_ORDER64(Value);
    }
    inline uint8 MatAt(TConstArrayView<uint8> Cells, int32 Offset) { return Cells[Offset + Stride - 1]; }
    inline void Append(TArray<uint8>& Cells, int64 I, uint8 Material)
    {
        checkSlow(IsSolidMaterial(Material));
        const int32 Offset = Cells.AddUninitialized(Stride);
        const int64 Key = INTEL_ORDER64(I);
        FMemory::Memcpy(Cells.GetData() + Offset, &Key, sizeof(Key));
        Cells[Offset + Stride - 1] = Material;
    }
    inline bool ValidEncoding(TConstArrayView<uint8> Cells)
    {
        if (Cells.Num() % Stride || Cells.Num() > MaxCells * Stride) return false;
        int64 Last = MIN_int64;
        for (int32 Offset = 0; Offset < Cells.Num(); Offset += Stride)
        {
            const int64 Key = KeyAt(Cells,Offset);
            if (!ValidIndex(Key) || Key <= Last || !IsSolidMaterial(MatAt(Cells,Offset))) return false;
            Last = Key;
        }
        return true;
    }
    inline uint8 Find(TConstArrayView<uint8> Cells, int64 I)
    {
        if (Cells.Num() % Stride) return 0;
        int32 A = 0, B = Cells.Num() / Stride;
        while (A < B)
        {
            const int32 M = (A+B)/2;
            if (KeyAt(Cells, Stride*M) < I) A = M+1;
            else B = M;
        }
        return Stride*A < Cells.Num() && KeyAt(Cells,Stride*A) == I ? MatAt(Cells,Stride*A) : 0;
    }

    struct FChange { int64 Index; uint8 Before; uint8 After; };
    struct FStroke
    {
        ETool Tool = ETool::Place;
        uint8 Material = Wood;
        FIntVector From = FIntVector::ZeroValue;
        FIntVector To = FIntVector::ZeroValue;
    };
}
