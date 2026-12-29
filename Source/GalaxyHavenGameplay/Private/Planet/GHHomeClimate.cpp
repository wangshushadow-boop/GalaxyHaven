#include "Planet/GHHomeClimate.h"
#include "Planet/GHHomeLayout.h"
#include "Planet/GHPlanetNoise.h"
#include "Async/ParallelFor.h"
#include "Misc/Crc.h"
#include <gametools/planet/slope.hpp>
#include <gametools/terrain/field.hpp>
#include <gametools/terrain/hydrology.hpp>
#include <gametools/terrain/soil.hpp>
#include <cmath>

namespace GH::Planet
{
    namespace
    {
        namespace Basin = gametools::planet;
        namespace LandRules = gametools::terrain;

        constexpr double BankM = 7., LakeRadiusM = 9., MaxRiverRadiusM = 5.;
        constexpr LandRules::RiverChannel RiverProfile{.8, 2.2, 1.4, .5, .5};
        constexpr LandRules::WetnessRange TopographicRange{.01, 3., 7.5};

        FIntVector ClimateCell(FVector P)
        {
            return {FMath::FloorToInt32(P.X / 8.), FMath::FloorToInt32(P.Y / 8.), FMath::FloorToInt32(P.Z / 8.)};
        }

        // 一个顶点的插值影响不会越过相邻三角形。用最长弦为保护区和空间索引留足余量。
        double MaxChord(const Basin::SphereGrid& Grid, double Radius)
        {
            const auto Points = Grid.directions();
            double LongestSquared = 0.;
            for (uint32 I = 0; I < Points.size(); ++I)
            for (uint32 J : Grid.neighbors(I))
                if (J > I)
                    LongestSquared = FMath::Max(LongestSquared,
                        FVector::DistSquared(FromPointM(Points[I]), FromPointM(Points[J])));
            return FMath::Sqrt(LongestSquared) * Radius + .001;
        }

        std::optional<std::vector<double>> MoveTopsoil(const Basin::SphereGrid& Grid, double Radius,
            const FGHPlanetTemplateRow& Config, const std::vector<double>& Heights,
            std::vector<LandRules::SoilCell>& Cells)
        {
            const auto Slopes = Basin::vertex_slopes(Grid, Radius, Heights);
            if (!Slopes) return {};
            for (size_t I = 0; I < Cells.size(); ++I)
                if (const auto& Edge = (*Slopes)[I].downhill)
                    Cells[I].downhill = LandRules::SoilDescent{Edge->neighbor, Edge->grade};

            // 稳定坡度 20%，每超出 10% 提议移走 0.3 米。坡脚最多额外堆积 1.5 米。
            const double Limit = Config.ReliefM;
            return LandRules::soil_deltas(Cells, {.2, 3., 2.5, Config.SoilDepthM + 1.5, -Limit, Limit});
        }
    }

    bool FHomeClimate::Build(uint32 Seed, double RadiusM, const FGHPlanetTemplateRow& Config,
        const FHomeLayout& Layout, TFunctionRef<double(FVector)> BaseHeight)
    {
        Grid = Basin::SphereGrid::build(Config.TemplateId == TEXT("Forest") ? 6 : 4);
        if (!Grid) return false;
        Radius = RadiusM;
        Reaches.Reset();
        Nearby.Reset();

        const auto Directions = Grid->directions();
        const auto Areas = Basin::vertex_areas(*Grid, Radius);
        if (!Areas) return false;
        const int32 Count = int32(Directions.size());
        const double EdgeM = MaxChord(*Grid, Radius);
        // 河段任一点距较近端点不超过半条弦。河岸和湖岸也不能进入保护带。
        const double WaterMargin = BankM + FMath::Max(LakeRadiusM, MaxRiverRadiusM + .5 * EdgeM);
        const bool bWet = Config.RunoffPercent > 0;
        const auto Rain = MakePlanetNoise(Seed, "climate/rain", 56.);
        std::vector<double> Heights(Count);
        std::vector<LandRules::SoilCell> SoilCells(Count);
        std::vector<Basin::Catchment> Catchments(bWet ? Count : 0);
        TArray<int32> RainMM;
        RainMM.SetNumUninitialized(Count);
        ParallelFor(Count, [&](int32 I)
        {
            const FVector Unit = FromPointM(Directions[I]);
            const FVector P = Unit * Radius;
            const double Gap = Layout.ProtectionDistance(Unit, Config.PlateauRadiusM);
            const double Area = (*Areas)[I];
            Heights[I] = QuantizeM(BaseHeight(Unit));
            SoilCells[I] = {Area, Heights[I], double(Config.SoilDepthM), {}, Gap <= EdgeM};
            const double Variation = Rain.GetNoise(float(P.X), float(P.Y), float(P.Z));
            RainMM[I] = FMath::RoundToInt(Config.RainfallMm * (1. + .75 * Variation));
            if (bWet)
            {
                // 一毫米降水落在一平方米上等于一升。本地产流只取整一次。
                const int64 Liters = FMath::RoundToInt64(Area * RainMM[I] * Config.RunoffPercent / 100.);
                Catchments[I] = {0, Gap <= WaterMargin, Liters, Area};
            }
        });

        const auto Delta = MoveTopsoil(*Grid, Radius, Config, Heights, SoilCells);
        if (!Delta) return false;
        Vertices.SetNumUninitialized(Count);
        int32 Lake = INDEX_NONE;
        double CappedArea = 0., TotalArea = 0.;
        Hash = uint32(Config.BaseTemperatureC);
        for (int32 I = 0; I < Count; ++I)
        {
            // 搬运按未量化的体积结算，之后统一用毫米地表做坡度、排水和双端摘要。
            const int32 DeltaMM = int32(std::round((*Delta)[I] * 1000.));
            const int32 HeightMM = int32(std::round(Heights[I] * 1000.)) + DeltaMM;
            Heights[I] = HeightMM / 1000.;
            Vertices[I].DeltaMM = DeltaMM;
            if (DeltaMM)
            {
                const FVector Center = FromPointM(Directions[I]) * Radius;
                Index(FBox::BuildAABB(Center, FVector(EdgeM)), INDEX_NONE);
            }
            TotalArea += (*Areas)[I];
            if (FMath::Abs(HeightMM) == Config.ReliefM * 1000) CappedArea += (*Areas)[I];
            const int32 Values[] = {HeightMM, DeltaMM, RainMM[I]};
            Hash = FCrc::MemCrc32(Values, sizeof(Values), Hash);
            if (!bWet) continue;
            auto& Cell = Catchments[I];
            Cell.height_mm = HeightMM;
            if (!Cell.outflow_only && (Lake == INDEX_NONE || HeightMM < Catchments[Lake].height_mm)) Lake = I;
        }
        UE_LOG(LogTemp, Display, TEXT("GalaxyHaven landform seed=%u vertices=%d capped_pct=%.3f"),
            Seed, Count, 100. * CappedArea / TotalArea);

        // 搬运改变了坡度。湿度与侵蚀共用搬运后、河床下切前的真实地形。
        const auto Slopes = Basin::vertex_slopes(*Grid, Radius, Heights);
        if (!Slopes) return false;
        for (int32 I = 0; I < Count; ++I)
        {
            auto& Vertex = Vertices[I];
            Vertex.Grade10000 = FMath::RoundToInt32((*Slopes)[I].max_grade * 10000.);
            Vertex.Moisture10000 = FMath::RoundToInt32(FMath::Min(1., RainMM[I] / 1500.) * 10000.);
        }
        if (bWet && !Drain(Catchments, Lake, int64(Config.RiverThresholdM3) * 1000)) return false;
        for (const auto& Vertex : Vertices)
        {
            const int32 Values[] = {Vertex.Grade10000, Vertex.Moisture10000};
            Hash = FCrc::MemCrc32(Values, sizeof(Values), Hash);
        }
        return true;
    }

    bool FHomeClimate::Drain(std::span<const Basin::Catchment> Cells, int32 Lake, int64 Threshold)
    {
        if (Lake == INDEX_NONE || Threshold <= 0) return false;
        const auto Flows = Basin::drainage(*Grid, Cells, Lake);
        if (!Flows) return false;
        const auto Directions = Grid->directions();
        const FVector Sink = FromPointM(Directions[Lake]) * Radius;
        AddReach({Sink, Sink, LakeRadiusM, 3.5, true});
        for (int32 I = 0; I < Vertices.Num(); ++I)
        {
            const auto& Flow = (*Flows)[I];
            auto& Vertex = Vertices[I];
            const auto Wet = LandRules::topographic_wetness(Cells[I].area_m2, Flow.area_m2,
                Vertex.Grade10000 / 10000., TopographicRange);
            if (!Wet) return false;
            // 地势最多修正当地雨量项的三成，缺水时不会凭空增湿。
            const double Factor = .7 + .6 * Wet->weight;
            Vertex.Moisture10000 = FMath::Min(10000, FMath::RoundToInt32(Vertex.Moisture10000 * Factor));
            const int32 Next = Flow.downstream ? int32(*Flow.downstream) : INDEX_NONE;
            const int64 Water[] = {Next, Flow.liters, FMath::RoundToInt64(Flow.area_m2 * 10000.)};
            Hash = FCrc::MemCrc32(Water, sizeof(Water), Hash);
            if (Next == INDEX_NONE || Cells[I].outflow_only || Flow.liters < Threshold) continue;

            const auto Length = Basin::arc_length(Directions[I], Directions[Next], Radius);
            if (!Length || *Length <= 0.) return false;
            const double Grade = (Cells[I].height_mm - Cells[Next].height_mm) * .001 / *Length;
            const double Ratio = double(Flow.liters) / double(Threshold);
            const auto Depth = LandRules::river_incision(Ratio, Grade, RiverProfile);
            if (!Depth) return false;
            const double Width = FMath::Lerp(2., MaxRiverRadiusM, FMath::Min(1., .25 * std::sqrt(Ratio)));
            AddReach({FromPointM(Directions[I]) * Radius, FromPointM(Directions[Next]) * Radius,
                QuantizeM(Width), QuantizeM(*Depth), false});
        }
        return Reaches.Num() > 1;
    }

    void FHomeClimate::Index(const FBox& Bounds, int32 ReachId)
    {
        const auto Lo = ClimateCell(Bounds.Min), Hi = ClimateCell(Bounds.Max);
        for (int32 Z = Lo.Z; Z <= Hi.Z; ++Z)
        for (int32 Y = Lo.Y; Y <= Hi.Y; ++Y)
        for (int32 X = Lo.X; X <= Hi.X; ++X)
        {
            auto& Region = Nearby.FindOrAdd(FIntVector(X,Y,Z));
            if (ReachId == INDEX_NONE) Region.bMovedSoil = true;
            else Region.Reaches.Add(ReachId);
        }
    }

    void FHomeClimate::AddReach(const FWaterReach& Reach)
    {
        const int32 Shape[] = {FMath::RoundToInt32(Reach.Width * 1000.), FMath::RoundToInt32(Reach.Depth * 1000.)};
        Hash = FCrc::MemCrc32(Shape, sizeof(Shape), Hash);
        const FBox Bounds(Reach.A.ComponentMin(Reach.B), Reach.A.ComponentMax(Reach.B));
        Index(Bounds.ExpandBy(Reach.Width + BankM), Reaches.Add(Reach));
    }

    FHomeClimate::FChange FHomeClimate::Sample(FVector Unit, FEnvironment* Environment) const
    {
        FChange Result;
        const FVector P = Unit * Radius;
        const auto* Region = Nearby.Find(ClimateCell(P));
        // 纯几何采样只在土厚发生变化的邻域定位球面三角形。
        if (Environment || (Region && Region->bMovedSoil))
        {
            const auto Location = Grid->locate(ToPointM(Unit));
            if (!Location) return Result;
            const auto& Face = Grid->triangles()[Location->triangle];
            for (int32 I = 0; I < 3; ++I)
            {
                const auto& Vertex = Vertices[Face[I]];
                const double W = Location->weights[I];
                Result.SoilDeltaM += W * Vertex.DeltaMM * .001;
                if (Environment)
                {
                    Environment->RegionalGrade += W * Vertex.Grade10000 * .0001;
                    Environment->Moisture += W * Vertex.Moisture10000 * .0001;
                }
            }
        }
        if (Environment) Environment->Moisture = FMath::Clamp(Environment->Moisture, 0., 1.);
        if (!Region) return Result;
        // 同一横断面同时决定下切与细节衰减。交汇处取最大值，避免重复挖深。
        for (int32 Id : Region->Reaches)
        {
            const auto& Reach = Reaches[Id];
            const FVector Foot = Reach.bLake ? Reach.A : FMath::ClosestPointOnSegment(P, Reach.A, Reach.B);
            const double D2 = FVector::DistSquared(P, Foot);
            if (D2 >= FMath::Square(Reach.Width + (Environment ? BankM : 0.))) continue;
            const double D = std::sqrt(D2);
            const double Weight = *LandRules::falloff(D, Reach.Width);
            Result.DepthM = FMath::Max(Result.DepthM, Weight * Reach.Depth);
            Result.BedWeight = FMath::Max(Result.BedWeight, Weight);
            if (Environment)
            {
                auto& Water = Reach.bLake ? Environment->Lake : Environment->River;
                Water = FMath::Max(Water, Weight);
                const double Bank = *LandRules::falloff(FMath::Max(0., D - Reach.Width), BankM);
                Environment->Bank = FMath::Max(Environment->Bank, Bank);
            }
        }
        if (Environment) Environment->Moisture = FMath::Max(Environment->Moisture, Environment->Bank);
        return Result;
    }
}
