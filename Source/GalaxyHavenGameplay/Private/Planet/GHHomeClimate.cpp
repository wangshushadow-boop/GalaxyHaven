#include "Planet/GHHomeClimate.h"
#include "Planet/GHHomeLayout.h"
#include "Galaxy/GalaxyMap.h"
#include "Misc/Crc.h"
#include <gametools/terrain/field.hpp>
#include <cmath>
#include <queue>

THIRD_PARTY_INCLUDES_START
#include <FastNoiseLite.h>
THIRD_PARTY_INCLUDES_END

namespace GH::Planet
{
    namespace
    {
        constexpr double BankM = 7.;
        constexpr int32 ReserveLevelMm = 30000; // 高于模板最大起伏，预留区只向外排水。

        FIntVector RiverCell(FVector P)
        {
            return {FMath::FloorToInt32(P.X / 8.), FMath::FloorToInt32(P.Y / 8.), FMath::FloorToInt32(P.Z / 8.)};
        }

        struct FCatchment
        {
            FVector Unit;
            double Area = 0.;
            int32 HeightMm = 0;
            int32 Downstream = INDEX_NONE;
            int64 Liters = 0;
        };

        // 每个球面三角形的立体角乘以半径平方得到面积，三顶点各分一份。
        void AssignArea(const gametools::planet::SphereGrid& Grid, double Radius, TArray<FCatchment>& Cells)
        {
            for (const auto& Face : Grid.triangles())
            {
                const FVector A = Cells[Face[0]].Unit, B = Cells[Face[1]].Unit, C = Cells[Face[2]].Unit;
                const double Angle = 2. * std::atan2(FMath::Abs(A.Dot(B.Cross(C))), 1. + A.Dot(B) + B.Dot(C) + C.Dot(A));
                for (uint32 I : Face) Cells[I].Area += Angle * Radius * Radius / 3.;
            }
        }

        bool Drain(const gametools::planet::SphereGrid& Grid, TArray<FCatchment>& Cells, int32 Lake)
        {
            // 从内流湖向外填洼。队列先比较排水高程，再比较稳定编号。
            // 每格只入队一次，下游必然已经出队，因此平地也不会成环。
            using FEntry = std::pair<int32, int32>;
            std::priority_queue<FEntry, std::vector<FEntry>, std::greater<>> Queue;
            Queue.emplace(Cells[Lake].HeightMm, Lake);
            TArray<int32> Order;
            while (!Queue.empty())
            {
                const auto [Level, I] = Queue.top();
                Queue.pop();
                Order.Add(I);
                for (const uint32 N : Grid.neighbors(I))
                {
                    auto& Next = Cells[N];
                    if (int32(N) == Lake || Next.Downstream != INDEX_NONE) continue;
                    // 预留区不接收外侧上游。内部按离边界的层数排出，避免在出口截断一条河。
                    if (Level >= ReserveLevelMm && Next.HeightMm < ReserveLevelMm) return false;
                    Next.Downstream = I;
                    const int32 NextLevel = Level >= ReserveLevelMm ? Level + 1 : FMath::Max(Next.HeightMm, Level);
                    Queue.emplace(NextLevel, int32(N));
                }
            }
            if (Order.Num() != Cells.Num()) return false;
            int64 Total = 0;
            for (const auto& Cell : Cells) Total += Cell.Liters;
            for (int32 I = Order.Num() - 1; I > 0; --I)
            {
                const auto& Cell = Cells[Order[I]];
                Cells[Cell.Downstream].Liters += Cell.Liters;
            }
            return Cells[Lake].Liters == Total;
        }
    }

    bool FHomeClimate::Build(uint32 Seed, double RadiusM, const FGHPlanetTemplateRow& Config,
        const FHomeLayout& Layout, TFunctionRef<double(FVector)> BaseHeight)
    {
        // 初林的直径为 400～600 米，六级网格的边长小于 7 米岸带宽度。
        Grid = gametools::planet::SphereGrid::build(Config.TemplateId == TEXT("Forest") ? 6 : 4);
        if (!Grid) return false;
        Radius = RadiusM;
        BaseTemperature = Config.BaseTemperatureC;
        Reaches.Reset();
        Nearby.Reset();

        FastNoiseLite Rain(static_cast<int32>(Galaxy::Sample(Seed, "climate/rain")));
        Rain.SetFrequency(1.f / 56.f);
        Rain.SetNoiseType(FastNoiseLite::NoiseType_OpenSimplex2S);
        const auto Directions = Grid->directions();
        RainMm.SetNum(int32(Directions.size()));
        for (int32 I = 0; I < RainMm.Num(); ++I)
        {
            const FVector P = FromPointM(Directions[I]) * Radius;
            const double Variation = Rain.GetNoise(float(P.X), float(P.Y), float(P.Z));
            RainMm[I] = FMath::RoundToInt(Config.RainfallMm * (1. + .75 * Variation));
        }
        Hash = FCrc::MemCrc32(RainMm.GetData(), RainMm.Num() * sizeof(int32), uint32(Config.BaseTemperatureC));
        if (!Config.RunoffPercent) return true;

        // 在基准球上给台地、通路和洞道留出保护带，覆盖网格边长、河宽及湖盆半径。
        TArray<FVector> Protected;
        for (const auto& P : Layout.Trail) Protected.Add(P.GetSafeNormal() * Radius);
        for (const auto& P : Layout.MineFloor) Protected.Add(P.GetSafeNormal() * Radius);
        TArray<FCatchment> Cells;
        Cells.SetNum(RainMm.Num());
        int32 Lake = INDEX_NONE;
        for (int32 I = 0; I < Cells.Num(); ++I)
        {
            auto& Cell = Cells[I];
            Cell.Unit = FromPointM(Directions[I]);
            const FVector P = Cell.Unit * Radius;
            if (Protected.ContainsByPredicate([P](FVector Center) { return FVector::DistSquared(P, Center) < 26.*26.; }))
            {
                Cell.HeightMm = ReserveLevelMm;
                continue;
            }
            Cell.HeightMm = FMath::RoundToInt32(BaseHeight(Cell.Unit) * 1000.);
            if (Lake == INDEX_NONE || Cell.HeightMm < Cells[Lake].HeightMm) Lake = I;
        }
        if (Lake == INDEX_NONE || Config.RiverThresholdM3 <= 0) return false;
        AssignArea(*Grid, Radius, Cells);
        // 1 毫米降水落在 1 平方米上等于 1 升。只在本地产流时取整，之后按升精确累加。
        for (int32 I = 0; I < Cells.Num(); ++I)
            Cells[I].Liters = FMath::RoundToInt64(Cells[I].Area * RainMm[I] * Config.RunoffPercent / 100.);
        if (!Drain(*Grid, Cells, Lake)) return false;

        const FVector Sink = Cells[Lake].Unit * Radius;
        Index({Sink, Sink, 9., 3.5, true});
        const int64 Threshold = int64(Config.RiverThresholdM3) * 1000;
        for (const auto& Cell : Cells)
        {
            Hash = FCrc::MemCrc32(&Cell.Downstream, sizeof(Cell.Downstream), Hash);
            Hash = FCrc::MemCrc32(&Cell.Liters, sizeof(Cell.Liters), Hash);
            if (Cell.Downstream == INDEX_NONE || Cell.HeightMm == ReserveLevelMm || Cell.Liters < Threshold) continue;
            const double Size = FMath::Min(1., .25 * std::sqrt(double(Cell.Liters) / double(Threshold)));
            Index({Cell.Unit * Radius, Cells[Cell.Downstream].Unit * Radius, 2. + 3.*Size, .8 + 1.4*Size, false});
        }
        return Reaches.Num() > 1;
    }

    void FHomeClimate::Index(const FReach& Reach)
    {
        const int32 Id = Reaches.Add(Reach);
        const FVector Pad(Reach.Width + BankM);
        const auto Lo = RiverCell(Reach.A.ComponentMin(Reach.B) - Pad);
        const auto Hi = RiverCell(Reach.A.ComponentMax(Reach.B) + Pad);
        for (int32 Z = Lo.Z; Z <= Hi.Z; ++Z)
        for (int32 Y = Lo.Y; Y <= Hi.Y; ++Y)
        for (int32 X = Lo.X; X <= Hi.X; ++X)
            Nearby.FindOrAdd(FIntVector(X,Y,Z)).Add(Id);
    }

    // 河床和岸边共用短弦距离。汇合处取最大下切量，防止相邻河段重复挖深。
    double FHomeClimate::SampleBed(FVector P, FEnvironment* Climate) const
    {
        const auto* Local = Nearby.Find(RiverCell(P));
        if (!Local) return 0.;
        double Depth = 0.;
        for (int32 Id : *Local)
        {
            const auto& Reach = Reaches[Id];
            const FVector Foot = Reach.bLake ? Reach.A : FMath::ClosestPointOnSegment(P, Reach.A, Reach.B);
            const double D2 = FVector::DistSquared(P, Foot);
            if (D2 >= FMath::Square(Reach.Width + (Climate ? BankM : 0.))) continue;
            const double D = std::sqrt(D2);
            const double Weight = *gametools::terrain::falloff(D, Reach.Width);
            Depth = FMath::Max(Depth, Weight * Reach.Depth);
            if (Climate)
            {
                auto& Bed = Reach.bLake ? Climate->Lake : Climate->River;
                Bed = FMath::Max(Bed, Weight);
                const double Bank = *gametools::terrain::falloff(FMath::Max(0., D - Reach.Width), BankM);
                Climate->Bank = FMath::Max(Climate->Bank, Bank);
            }
        }
        return Depth;
    }

    double FHomeClimate::Incision(FVector Unit) const
    {
        return Reaches.IsEmpty() ? 0. : SampleBed(Unit * Radius, nullptr);
    }

    FEnvironment FHomeClimate::Environment(FVector Unit, double HeightM) const
    {
        FEnvironment Result{};
        const auto Sample = Grid->locate(ToPointM(Unit));
        if (!Sample) return Result;
        const auto& Face = Grid->triangles()[Sample->triangle];
        double Rain = 0.;
        for (int32 I = 0; I < 3; ++I) Rain += RainMm[Face[I]] * Sample->weights[I];
        Result.TemperatureC = BaseTemperature - 26. * Unit.Z * Unit.Z - .4 * HeightM;
        Result.Moisture = FMath::Clamp(Rain / 1500., 0., 1.);
        if (!Reaches.IsEmpty())
        {
            const double Depth = SampleBed(Unit * Radius, &Result);
            Result.Moisture = FMath::Max(Result.Moisture, Result.Bank);
            if (Depth > 0.) Result.Bank = 0.;
        }
        return Result;
    }
}
