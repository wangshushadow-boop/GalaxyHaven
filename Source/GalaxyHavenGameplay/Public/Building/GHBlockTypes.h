#pragma once

#include "CoreMinimal.h"

namespace GH::Building::Block
{
    // 地基顶面中心为格线原点，格坐标右手系 Y 向上，UE 局部位置按厘米计算。
    constexpr int32 Width = 20, Height = 32, Side = 16, Count = Width * Height * Width;
    constexpr double Size = 20.;
    constexpr uint8 Wood = 1, Stone = 2, Iron = 3, Copper = 4;
    constexpr bool IsSolidMaterial(uint8 Material) { return Material >= Wood && Material <= Copper; }
    enum class ETool : uint8 { Place, Line, Fill, Erase, Replace, Repair, Shoot, Shell };
    constexpr bool IsShot(ETool Tool) { return Tool == ETool::Shoot || Tool == ETool::Shell; }

    inline bool Contains(FIntVector P)
    {
        return P.X >= -10 && P.X < 10 && P.Y >= 0 && P.Y < Height && P.Z >= -10 && P.Z < 10;
    }
    inline int32 Index(FIntVector P) { return ((P.Z + 10) * Height + P.Y) * Width + P.X + 10; }
    inline FIntVector Coord(int32 I) { return {I % Width - 10, I / Width % Height, I / (Width * Height) - 10}; }
    inline FVector Center(FIntVector P) { return FVector(-P.Z - .5, P.X + .5, P.Y + .5) * Size; }

    // 每个连通片保存升序、非重复的实心格。低 14 位为格号，高 2 位为材质，小端存储。
    // 空格不进稀疏表，材质码 0 留给铜矿。对外及临时网格仍用 0 空、1 木、2 石、3 铁矿、4 铜矿。
    inline int32 KeyAt(TConstArrayView<uint8> Cells, int32 Offset)
    {
        return Cells[Offset] | ((Cells[Offset+1] & 63) << 8);
    }
    inline uint8 MatAt(TConstArrayView<uint8> Cells, int32 Offset)
    {
        const uint8 Code = Cells[Offset+1] >> 6;
        return Code ? Code : Copper;
    }
    inline void Append(TArray<uint8>& Cells, int32 I, uint8 Material)
    {
        checkSlow(IsSolidMaterial(Material));
        Cells.Add(uint8(I));
        Cells.Add(uint8((I >> 8) | ((Material & 3) << 6)));
    }
    inline uint8 Find(TConstArrayView<uint8> Cells, int32 I)
    {
        int32 A = 0, B = Cells.Num() / 2;
        while (A < B)
        {
            const int32 M = (A+B)/2;
            if (KeyAt(Cells, 2*M) < I) A = M+1;
            else B = M;
        }
        return 2*A < Cells.Num() && KeyAt(Cells,2*A) == I ? MatAt(Cells,2*A) : 0;
    }

    struct FChange { int32 Index; uint8 Before; uint8 After; };
    struct FStroke
    {
        ETool Tool = ETool::Place;
        uint8 Material = Wood;
        FIntVector From = FIntVector::ZeroValue;
        FIntVector To = FIntVector::ZeroValue;
    };
}
