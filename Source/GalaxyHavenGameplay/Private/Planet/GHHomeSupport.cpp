#include "Planet/GHHomeTerrain.h"

namespace GH::Planet
{
    namespace
    {
        const FIntVector Faces[] = {{1,0,0}, {-1,0,0}, {0,1,0}, {0,-1,0}, {0,0,1}, {0,0,-1}};

        struct FLoad
        {
            int32 Depth = -1;
            double Weight = 0;
            FVector Moment = FVector::ZeroVector;
        };

        // 局部静力近似。窗口边缘承担远端反力，按最短支撑路径反向分配自重和弯矩。
        // 是否完全脱离星球另行跨窗口搜索，不把网格区块边界当成固定支座。
        TArray<FIntVector> Overloaded(const FHomeTerrain& Field, const FBox& CutBounds)
        {
            constexpr int32 Margin = 8;
            const FIntVector Lo = FIntVector(CutBounds.Min) - FIntVector(Margin);
            const FIntVector Size = FIntVector(CutBounds.Max) - Lo + FIntVector(Margin + 1);
            const auto Index = [Size](FIntVector P) { return P.X + Size.X * (P.Y + Size.Y * P.Z); };
            TArray<FLoad> Cells;
            Cells.SetNum(Size.X * Size.Y * Size.Z);
            TArray<FIntVector> Order;
            for (int32 Z = 0; Z < Size.Z; ++Z)
            for (int32 Y = 0; Y < Size.Y; ++Y)
            for (int32 X = 0; X < Size.X; ++X)
            {
                const FIntVector P(X,Y,Z);
                if (Field.Density(Lo + P) >= 0) continue;
                auto& Cell = Cells[Index(P)];
                Cell.Weight = FFallenRock::DensityKgM3 * 9.8; // 牛顿
                if (!X || !Y || !Z || X == Size.X-1 || Y == Size.Y-1 || Z == Size.Z-1)
                {
                    Cell.Depth = 0;
                    Order.Add(P);
                }
            }
            for (int32 I = 0; I < Order.Num(); ++I)
            {
                const FIntVector P = Order[I];
                for (const auto& D : Faces)
                {
                    const auto Q = P + D;
                    if (Q.X < 0 || Q.Y < 0 || Q.Z < 0 || Q.X >= Size.X || Q.Y >= Size.Y || Q.Z >= Size.Z) continue;
                    auto& Next = Cells[Index(Q)];
                    if (Next.Weight == 0 || Next.Depth >= 0) continue;
                    Next.Depth = Cells[Index(P)].Depth + 1;
                    Order.Add(Q);
                }
            }

            TArray<FIntVector> Broken;
            for (int32 I = Order.Num() - 1; I >= 0; --I)
            {
                const FIntVector P = Order[I];
                const auto& Cell = Cells[Index(P)];
                if (Cell.Depth == 0) break;
                const auto World = Lo + P;
                const FVector Down = -FVector(World).GetSafeNormal();
                int32 Supports = 0;
                for (const auto& D : Faces)
                    Supports += Cells[Index(P + D)].Depth == Cell.Depth - 1;

                // 单位方截面 A=1 m²，截面模量 W=1/6 m³。只让本次开挖附近的承重面发生破坏。
                constexpr double StrengthPa = 4.e6;
                const double Stress = (Cell.Weight + 6 * Cell.Moment.Size()) / Supports;
                if (Stress > StrengthPa && CutBounds.ComputeSquaredDistanceToPoint(FVector(World)) <= 4)
                {
                    Broken.Add(World);
                    continue;
                }
                for (const auto& D : Faces)
                {
                    auto& Below = Cells[Index(P + D)];
                    if (Below.Depth != Cell.Depth - 1) continue;
                    Below.Weight += Cell.Weight / Supports;
                    Below.Moment += (Cell.Moment - FVector(D).Cross(Down * Cell.Weight)) / Supports;
                }
            }
            return Broken;
        }

        // 在深层寻找连续岩段。若主轴已被隧道贯穿，转到偏离球心的平行剖面。
        FIntVector Bedrock(const FHomeTerrain& Field)
        {
            const int32 R = FMath::FloorToInt(Field.Radius() * .45);
            FIntVector Root(0);
            int32 Longest = 0;
            for (int32 Offset : {0, R / 3, -R / 3})
            for (int32 Axis = 0; Axis < 3; ++Axis)
            {
                int32 Length = 0;
                for (int32 I = -R; I <= R; ++I)
                {
                    FIntVector P(Offset);
                    P[Axis] = I;
                    Length = Field.Density(P) < 0 ? Length + 1 : 0;
                    if (Length <= Longest) continue;
                    Longest = Length;
                    Root = P;
                    Root[Axis] -= Length / 2;
                }
                if (Longest == 2 * R + 1) return Root;
            }
            return Root;
        }
    }

    void FHomeTerrain::Collapse(const TArray<FIntVector>& Cut)
    {
        FBox Hole(ForceInit);
        for (const auto& P : Cut) Hole += FVector(P);
        const auto Broken = Overloaded(*this, Hole);
        TSet<FIntVector> Loose;
        for (const auto& P : Broken)
        {
            Changes.Add(P, .5f);
            Loose.Add(P);
        }

        // 仅切口和断裂面相邻的连通分量可能失去支撑。优先向基岩查找，命中已验证路径即可停止。
        const FIntVector Root = Bedrock(*this);
        TSet<FIntVector> Supported;
        if (Density(Root) < 0) Supported.Add(Root);
        // 若深层基岩本身被隔离，保留行星主体。避免误把整颗星球转成数万个动态刚体。
        const double BulkVolume = FMath::Cube(RadiusM * .5);
        const auto Inspect = [&](FIntVector Seed)
        {
            if (Supported.Contains(Seed) || Density(Seed) >= 0) return;
            TSet<FIntVector> Seen;
            TArray<FIntVector> Stack;
            Stack.Add(Seed);
            Seen.Add(Seed);
            while (!Stack.IsEmpty())
            {
                const auto P = Stack.Pop(EAllowShrinking::No);
                int32 Best = INDEX_NONE;
                double Distance = DBL_MAX;
                for (const auto& D : Faces)
                {
                    const auto Q = P + D;
                    if (Supported.Contains(Q) || Seen.Num() >= BulkVolume)
                    {
                        Supported.Append(Seen);
                        return;
                    }
                    if (Seen.Contains(Q) || Density(Q) >= 0) continue;
                    Seen.Add(Q);
                    const int32 Index = Stack.Add(Q);
                    const double R2 = FVector(Q - Root).SizeSquared();
                    if (R2 < Distance)
                    {
                        Best = Index;
                        Distance = R2;
                    }
                }
                if (Best != INDEX_NONE) Stack.Swap(Best, Stack.Num() - 1);
            }
            for (const auto& P : Seen) Changes.Add(P, .5f);
            Loose.Append(Seen);
        };
        for (const auto& P : Cut) for (const auto& D : Faces) Inspect(P + D);
        for (const auto& P : Broken) for (const auto& D : Faces) Inspect(P + D);

        // 大片岩层按有限尺寸分裂。每块只能包含面相连的采样点，不把相邻孤岛焊在一起。
        for (const auto& Seed : Loose.Array())
        {
            if (!Loose.Remove(Seed)) continue;
            auto Rock = MakeShared<FFallenRock>();
            Rock->Origin = Seed;
            Rock->Cells.Add(Seed);
            FIntVector High = Seed;
            for (int32 I = 0; I < Rock->Cells.Num(); ++I)
            {
                const FIntVector P = Rock->Cells[I];
                for (const auto& D : Faces)
                {
                    const auto Q = P + D;
                    if (!Loose.Contains(Q)) continue;
                    const auto Min = Rock->Origin.ComponentMin(Q);
                    const auto Max = High.ComponentMax(Q);
                    if ((Max - Min).GetMax() >= FFallenRock::Side) continue;
                    Loose.Remove(Q);
                    Rock->Origin = Min;
                    High = Max;
                    Rock->Cells.Add(Q);
                }
            }
            Fallen.Add(Rock);
        }
    }
}
