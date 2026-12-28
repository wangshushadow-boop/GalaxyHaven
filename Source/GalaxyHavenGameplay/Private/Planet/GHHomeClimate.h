#pragma once

#include "Planet/GHEnvironment.h"
#include <gametools/planet/grid.hpp>

struct FGHPlanetTemplateRow;

namespace GH::Planet
{
    struct FHomeLayout;

    // 气候与汇流共用一张基准球网。建成后只保留降雨场和有实际影响的河段。
    class FHomeClimate
    {
    public:
        bool Build(uint32 Seed, double RadiusM, const FGHPlanetTemplateRow& Config,
            const FHomeLayout& Layout, TFunctionRef<double(FVector)> BaseHeight);
        double Incision(FVector Unit) const;
        FEnvironment Environment(FVector Unit, double HeightM) const;
        const gametools::planet::SphereGrid& SurfaceGrid() const { return *Grid; }
        uint32 Fingerprint() const { return Hash; }

    private:
        struct FReach
        {
            FVector A, B;
            double Width, Depth;
            bool bLake;
        };

        void Index(const FReach& Reach);
        double SampleBed(FVector P, FEnvironment* Climate) const;

        std::optional<gametools::planet::SphereGrid> Grid;
        TArray<int32> RainMm;
        TArray<FReach> Reaches;
        TMap<FIntVector, TArray<int32>> Nearby;
        double Radius = 0., BaseTemperature = 0.;
        uint32 Hash = 0;
    };
}
