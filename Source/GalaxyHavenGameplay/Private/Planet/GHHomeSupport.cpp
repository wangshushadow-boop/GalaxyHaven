#include "Planet/GHHomeTerrain.h"
#include "Planet/GHPlanetSpace.h"

namespace GH::Planet
{
    namespace
    {
        const FIntVector FaceOffsets[] = {{1,0,0}, {-1,0,0}, {0,1,0}, {0,-1,0}, {0,0,1}, {0,0,-1}};

        struct FLoad
        {
            int32 Depth = -1;
            bool bCracked = false;
            double Weight = 0;
            FVector Moment = FVector::ZeroVector;
        };

        // 局部静力近似。窗口边缘承担远端反力，按最短支撑路径反向分配自重和弯矩。
        // 是否完全脱离星球另行跨窗口搜索，不把网格区块边界当成固定支座。
        using FIsSolid = TFunctionRef<bool(FIntVector)>;
        TArray<FIntVector> Overloaded(FIsSolid Solid, const FBox& CutBounds, double StrengthPa)
        {
            constexpr int32 Margin = 8;
            constexpr double UnitWeight = FFallenRock::DensityKgM3 * 9.8; // 牛顿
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
                if (!Solid(Lo + P)) continue;
                auto& Cell = Cells[Index(P)];
                Cell.Weight = UnitWeight;
                if (!X || !Y || !Z || X == Size.X-1 || Y == Size.Y-1 || Z == Size.Z-1)
                {
                    Cell.Depth = 0;
                    Order.Add(P);
                }
            }

            // 每轮同时断开全部超载截面，再按剩下的支撑重新分载。只初始化一次密度窗口。
            const int32 Border = Order.Num();
            TArray<FIntVector> Broken;
            for (;;)
            {
                const int32 FirstBreak = Broken.Num();
                for (int32 I = 0; I < Order.Num(); ++I)
                {
                    const FIntVector P = Order[I];
                    for (const auto& D : FaceOffsets)
                    {
                        const auto Q = P + D;
                        if (Q.X < 0 || Q.Y < 0 || Q.Z < 0 || Q.X >= Size.X || Q.Y >= Size.Y || Q.Z >= Size.Z) continue;
                        auto& Next = Cells[Index(Q)];
                        if (Next.Weight == 0 || Next.Depth >= 0) continue;
                        Next.Depth = Cells[Index(P)].Depth + 1;
                        Order.Add(Q);
                    }
                }

                for (int32 I = Order.Num() - 1; I >= 0; --I)
                {
                    const FIntVector P = Order[I];
                    const auto& Cell = Cells[Index(P)];
                    if (Cell.Depth == 0) break;
                    const auto World = Lo + P;
                    const FVector Down = -FVector(World).GetSafeNormal();
                    int32 Supports = 0;
                    for (const auto& D : FaceOffsets)
                        Supports += Cells[Index(P + D)].Depth == Cell.Depth - 1;

                    // 单位方截面 A=1 m²，截面模量 W=1/6 m³。裂缝从切口附近沿断面向外延伸。
                    const double Stress = (Cell.Weight + 6 * Cell.Moment.Size()) / Supports;
                    if (Stress > StrengthPa && (Cell.bCracked || CutBounds.ComputeSquaredDistanceToPoint(FVector(World)) <= 4))
                    {
                        Broken.Add(World);
                        continue;
                    }
                    for (const auto& D : FaceOffsets)
                    {
                        auto& Below = Cells[Index(P + D)];
                        if (Below.Depth != Cell.Depth - 1) continue;
                        Below.Weight += Cell.Weight / Supports;
                        Below.Moment += (Cell.Moment - FVector(D).Cross(Down * Cell.Weight)) / Supports;
                    }
                }
                if (FirstBreak == Broken.Num()) return Broken;
                for (const auto& P : Order)
                {
                    auto& Cell = Cells[Index(P)];
                    if (Cell.Depth > 0) Cell.Depth = -1;
                    Cell.Weight = UnitWeight;
                    Cell.Moment = FVector::ZeroVector;
                }
                for (int32 I = FirstBreak; I < Broken.Num(); ++I)
                {
                    const FIntVector P = Broken[I] - Lo;
                    Cells[Index(P)].Weight = 0;
                    for (const auto& D : FaceOffsets) Cells[Index(P + D)].bCracked = true;
                }
                Order.SetNum(Border, EAllowShrinking::No);
            }
        }

        struct FRegion
        {
            TArray<FIntVector, TInlineAllocator<4>> Queue;
            int32 Next = 0;
            int32 Count = 1;
            int32 Parent = INDEX_NONE;
        };

        // 每个新断开的连通分量都接触切口或断面。只在这些分量之间比较实际体积。
        void FindDetached(FIsSolid Solid, const TArray<FIntVector>& Cut,
            const TArray<FIntVector>& Broken, TSet<FIntVector>& Loose)
        {
            TMap<FIntVector, int32> Owner;
            TArray<FRegion> Regions;
            TArray<int32> Active;
            const auto Seed = [&](const TArray<FIntVector>& Removed)
            {
                for (const auto& P : Removed)
                for (const auto& D : FaceOffsets)
                {
                    const auto Q = P + D;
                    if (Owner.Contains(Q) || !Solid(Q)) continue;
                    const int32 Id = Regions.AddDefaulted();
                    Regions[Id].Queue.Add(Q);
                    Owner.Add(Q, Id);
                    Active.Add(Id);
                }
            };
            Seed(Cut);
            Seed(Broken);

            const auto Root = [&](int32 Id)
            {
                while (Regions[Id].Parent != INDEX_NONE) Id = Regions[Id].Parent;
                return Id;
            };
            int32 Largest = INDEX_NONE;
            const auto Bigger = [&](int32 A, int32 B)
            {
                if (B == INDEX_NONE) return true;
                const int32 Diff = Regions[A].Count - Regions[B].Count;
                return Diff ? Diff > 0 : A < B;
            };

            // 每个分量每轮扩张一格，交会时小队列并入大队列。切断一条细长岩梁，
            // 星球主体只需找到比岩梁更多的实体点，无须从切口遍历到星心。
            while (!Active.IsEmpty())
            {
                if (Active.Num() == 1 && Largest == INDEX_NONE) return;
                if (Active.Num() == 1 && Bigger(Active[0], Largest))
                {
                    Largest = Active[0];
                    break;
                }
                for (int32 Id : Active)
                {
                    auto& Source = Regions[Id];
                    if (Source.Parent != INDEX_NONE) continue;
                    const auto P = Source.Queue[Source.Next++];
                    for (const auto& D : FaceOffsets)
                    {
                        const auto Q = P + D;
                        if (const auto* Found = Owner.Find(Q))
                        {
                            int32 Other = Root(*Found);
                            if (Other == Id) continue;
                            if (Bigger(Other, Id)) Swap(Id, Other);
                            auto& To = Regions[Id];
                            auto& From = Regions[Other];
                            To.Queue.Append(From.Queue.GetData() + From.Next, From.Queue.Num() - From.Next);
                            To.Count += From.Count;
                            From.Parent = Id;
                            From.Queue.Empty();
                        }
                        else if (Solid(Q))
                        {
                            Owner.Add(Q, Id);
                            Regions[Id].Queue.Add(Q);
                            ++Regions[Id].Count;
                        }
                    }
                }
                Active.RemoveAll([&](int32 Id)
                {
                    const auto& Region = Regions[Id];
                    if (Region.Parent != INDEX_NONE) return true;
                    if (Region.Next < Region.Queue.Num()) return false;
                    if (Bigger(Id, Largest)) Largest = Id;
                    return true;
                });
            }
            for (const auto& [P, Id] : Owner)
                if (Root(Id) != Largest) Loose.Add(P);
        }
    }

    TArray<TSharedRef<const FFallenRock>> FHomeTerrain::PlanCollapse(const FBrushPlan& Plan) const
    {
        if (Plan.Cut.IsEmpty()) return {};
        // 受力只需要实体的符号。叠加本笔切口和断面，无须复制或改写本局全部采样。
        TSet<FIntVector> Removed(Plan.Cut);
        const auto Solid = [&](FIntVector P) { return !Removed.Contains(P) && Density(P) < 0; };
        FBox Hole(ForceInit);
        for (const auto& P : Plan.Cut) Hole += FVector(P);
        const auto Broken = Overloaded(Solid, Hole, Plan.StrengthPa);
        Removed.Append(Broken);
        TSet<FIntVector> Loose;
        FindDetached(Solid, Plan.Cut, Broken, Loose);
        Loose.Append(Broken);

        // 大片岩层按有限尺寸分裂。每块只能包含面相连的采样点，不把相邻孤岛焊在一起。
        TArray<TSharedRef<const FFallenRock>> Parts;
        for (const auto& Seed : SortedChunks(Loose))
        {
            if (!Loose.Remove(Seed)) continue;
            auto Rock = MakeShared<FFallenRock>();
            Rock->Origin = Seed;
            Rock->Cells.Add(Seed);
            FIntVector High = Seed;
            for (int32 I = 0; I < Rock->Cells.Num(); ++I)
            {
                const FIntVector P = Rock->Cells[I];
                for (const auto& D : FaceOffsets)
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
            Parts.Add(Rock);
        }
        return Parts;
    }
}
