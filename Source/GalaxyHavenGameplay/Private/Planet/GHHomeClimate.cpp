#include "Planet/GHHomeClimate.h"
#include "Planet/GHHomeLayout.h"
#include "Galaxy/GalaxyMap.h"
#include "Misc/Crc.h"
#include <gametools/planet/drainage.hpp>
#include <gametools/terrain/field.hpp>
#include <cmath>

THIRD_PARTY_INCLUDES_START
#include <FastNoiseLite.h>
THIRD_PARTY_INCLUDES_END

namespace GH::Planet
{
    namespace
    {
        constexpr double BankM = 7.;

        FIntVector RiverCell(FVector P)
        {
            return {FMath::FloorToInt32(P.X / 8.), FMath::FloorToInt32(P.Y / 8.), FMath::FloorToInt32(P.Z / 8.)};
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
        const auto Areas = gametools::planet::vertex_areas(*Grid, Radius);
        if (!Areas || Config.RiverThresholdM3 <= 0) return false;
        std::vector<gametools::planet::Catchment> Cells(Directions.size());
        int32 Lake = INDEX_NONE;
        for (int32 I = 0; I < RainMm.Num(); ++I)
        {
            auto& Cell = Cells[I];
            // 一毫米降水落在一平方米上等于一升，只在本地产流时取整。
            Cell.runoff_l = FMath::RoundToInt64((*Areas)[I] * RainMm[I] * Config.RunoffPercent / 100.);
            const FVector Unit = FromPointM(Directions[I]);
            const FVector P = Unit * Radius;
            Cell.outflow_only = Protected.ContainsByPredicate([P](FVector Center)
            {
                return FVector::DistSquared(P, Center) < 26.*26.;
            });
            if (Cell.outflow_only) continue;
            Cell.height_mm = FMath::RoundToInt32(BaseHeight(Unit) * 1000.);
            if (Lake == INDEX_NONE || Cell.height_mm < Cells[Lake].height_mm) Lake = I;
        }
        if (Lake == INDEX_NONE) return false;
        const auto Flows = gametools::planet::drainage(*Grid, Cells, Lake);
        if (!Flows) return false;

        const FVector Sink = FromPointM(Directions[Lake]) * Radius;
        Index({Sink, Sink, 9., 3.5, true});
        const int64 Threshold = int64(Config.RiverThresholdM3) * 1000;
        for (int32 I = 0; I < RainMm.Num(); ++I)
        {
            const auto& Flow = (*Flows)[I];
            const int32 Downstream = Flow.downstream ? int32(*Flow.downstream) : INDEX_NONE;
            Hash = FCrc::MemCrc32(&Downstream, sizeof(Downstream), Hash);
            Hash = FCrc::MemCrc32(&Flow.liters, sizeof(Flow.liters), Hash);
            if (Downstream == INDEX_NONE || Cells[I].outflow_only || Flow.liters < Threshold) continue;
            const double Size = FMath::Min(1., .25 * std::sqrt(double(Flow.liters) / double(Threshold)));
            Index({FromPointM(Directions[I]) * Radius, FromPointM(Directions[Downstream]) * Radius,
                2. + 3.*Size, .8 + 1.4*Size, false});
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
