#pragma once

#include "AI/GHWildHabitat.h"

struct FGHMonsterCatalog;

namespace GH::AI
{
    struct FPopulationRules
    {
        int32 MinCount = 0, MaxCount = 0;
        static constexpr double GapM = 15., InnerM = 30., OuterM = 45.;
        static bool InRing(const Planet::FSurfaceSite& Site)
        {
            return InnerM <= Site.PlateauArcM && Site.PlateauArcM <= OuterM;
        }
    };

    struct FPopulationSpec { int32 Count, FirstSpecies; };
    struct FWildOrders
    {
        TArray<FWildSite> Sites;
        TMap<int32, TArray<int32>> ByMonster; // 有序样本下标，区别于球网顶点号
    };

    struct FPlacement
    {
        Planet::FSurfaceSite Site;
        bool bTrail;
    };

    struct FPlacementStats
    {
        FHabitatStats Habitat;
        int32 Selected = 0, Invalid = 0, Spacing = 0;
        int32 Priority = 0, Trail = 0, TrailChecks = 0;
        double Elapsed = 0.;
    };

    struct FPlacementBatch
    {
        int32 Count = 0, Candidates = 0;
        double RadiusM = 0., DetectionCm = 0.;
        uint32 Seed = 0, Round = 0;
        TOptional<FWildOrders> Orders;
        FPlacementStats Stats;
        int32 Quota() const { return FMath::Min(5, (Count * 15 + 99) / 100); }
    };

    TOptional<FPopulationSpec> MakePopulation(uint32 Seed, const FPopulationRules& Rules,
        TConstArrayView<int32> SortedSpecies);
    TOptional<FWildOrders> BuildOrders(TArray<FWildSite> Sites, const FGHMonsterCatalog& Catalog,
        TConstArrayView<int32> Species, uint32 Seed, uint32 Round);
    // 天然分布只读取种子、地貌与已占巢心，不依赖当前玩家或碰撞加载进度。
    TOptional<FPlacement> SelectSite(FPlacementBatch& Batch, int32 MonsterId, int32 Index,
        TConstArrayView<FVector> OccupiedUp, TFunctionRef<bool(const Planet::FSurfaceSite&)> Visible);
}
