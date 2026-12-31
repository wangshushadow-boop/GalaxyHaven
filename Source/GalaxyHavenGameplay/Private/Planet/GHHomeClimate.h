#pragma once

#include "Planet/GHEnvironment.h"
#include <gametools/planet/drainage.hpp>

struct FGHPlanetTemplateRow;

namespace GH::Planet
{
    struct FHomeLayout;

    // 一次生成后只读。临时土层请求、排水图和累计量不随区块保存。
    class FHomeClimate
    {
    public:
        bool Build(uint32 Seed, double RadiusM, const FGHPlanetTemplateRow& Config,
            const FHomeLayout& Layout, TFunctionRef<double(FVector)> BaseHeight);
        struct FChange
        {
            double SoilDeltaM = 0., DepthM = 0., BedWeight = 0.;
        };
        FChange Sample(FVector Unit, FEnvironment* Environment) const;
        const gametools::planet::SphereGrid& SurfaceGrid() const { return *Grid; }
        TConstArrayView<FWaterReach> WaterReaches() const { return Reaches; }
        uint32 Fingerprint() const { return Hash; }

    private:
        struct FVertex
        {
            int32 DeltaMM, Grade10000, Moisture10000;
        };

        struct FRegion
        {
            TArray<int32> Reaches;
            bool bMovedSoil = false;
        };

        bool Drain(std::span<const gametools::planet::Catchment> Cells, int32 Lake, int64 Threshold);
        void Index(const FBox& Bounds, int32 ReachId);
        void AddReach(const FWaterReach& Reach);

        const gametools::planet::SphereGrid* Grid = nullptr;
        TArray<FVertex> Vertices;
        TArray<FWaterReach> Reaches;
        TMap<FIntVector, FRegion> Nearby;
        double Radius = 0.;
        uint32 Hash = 0;
    };
}
