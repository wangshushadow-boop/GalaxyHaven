#include "Building/GHBlockGrid.h"

namespace GH::Building::Block
{
    // 与绞盘挂点使用相同的厘米容差。只对判格采样点内退 1 mm，表面点不变。
    static constexpr double ContactTolerance = .01;

    static bool InsideBlockBox(FVector Offset, FVector Extent)
    {
        return FMath::Abs(Offset.X) <= Extent.X + ContactTolerance &&
            FMath::Abs(Offset.Y) <= Extent.Y + ContactTolerance &&
            FMath::Abs(Offset.Z) <= Extent.Z + ContactTolerance;
    }

    bool PickCell(TConstArrayView<uint8> Cells, FVector Local, FVector LocalNormal,
        FVector BoxCenter, FVector BoxExtent, FIntVector& Out)
    {
        if (Cells.IsEmpty() || (Cells.Num() & 1) || Cells.Num() > 2 * Count ||
            Local.ContainsNaN() || LocalNormal.ContainsNaN() || BoxCenter.ContainsNaN() ||
            BoxExtent.ContainsNaN() || BoxExtent.GetMin() <= 0 ||
            !FMath::IsFinite(LocalNormal.SizeSquared()) || !LocalNormal.Normalize()) return false;

        // 先约束到整块地基的可编辑范围，避免异常远点转换整数时溢出。
        constexpr double HalfWidth = Width * Size * .5, HalfHeight = Height * Size * .5;
        if (!InsideBlockBox(Local - FVector(0,0,HalfHeight), FVector(HalfWidth,HalfWidth,HalfHeight)))
            return false;

        const FVector Offset = Local - BoxCenter;
        const FVector Probe = Local - LocalNormal * .1;
        if (!InsideBlockBox(Offset, BoxExtent) || !InsideBlockBox(Probe - BoxCenter, BoxExtent)) return false;
        // 视线起点穿入盒内时可能没有有效表面法线。
        int32 Axis = 0;
        for (int32 I = 1; I < 3; ++I)
            if (FMath::Abs(LocalNormal[I]) > FMath::Abs(LocalNormal[Axis])) Axis = I;
        if (FMath::Abs(Offset[Axis] - FMath::Sign(LocalNormal[Axis]) * BoxExtent[Axis]) > ContactTolerance)
            return false;

        const auto Select = [&](FIntVector P)
        {
            if (!Contains(P)) return false;
            const FVector C = Center(P);
            // 同片段可能有多个盒子。共享棱角处只考虑当前盒子实际覆盖的实心格。
            if (!InsideBlockBox(C - BoxCenter, BoxExtent - FVector(Size * .5)) ||
                !InsideBlockBox(Probe - C, FVector(Size * .5)) ||
                !InsideBlockBox(Local - C, FVector(Size * .5))) return false;
            const uint8 M = Find(Cells, Index(P));
            if (M != Wood && M != Stone) return false;
            Out = P;
            return true;
        };

        const FIntVector Main(FMath::FloorToInt(Probe.Y / Size),
            FMath::FloorToInt(Probe.Z / Size), FMath::FloorToInt(-Probe.X / Size));
        if (Select(Main)) return true;
        for (int32 X = Main.X - 1; X <= Main.X + 1; ++X)
        for (int32 Y = Main.Y - 1; Y <= Main.Y + 1; ++Y)
        for (int32 Z = Main.Z - 1; Z <= Main.Z + 1; ++Z)
            if (Select({X,Y,Z})) return true;
        return false;
    }
}
