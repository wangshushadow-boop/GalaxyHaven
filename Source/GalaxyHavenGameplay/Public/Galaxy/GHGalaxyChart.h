#pragma once

#include "CoreMinimal.h"
#include "Planet/GHPlanetGeneration.h"
#include "Planet/GHPlanetCatalog.h"
#include "GHGalaxyChart.generated.h"

namespace GH::Planet { class FHomeTerrain; }
class UGHWorldCatalogs;

// 星图上的导航数据。上游索引指向本次快照中的上一站，主星没有上一站。
USTRUCT()
struct FGHChartPlanet
{
    GENERATED_BODY()

    UPROPERTY()
    FString Id;

    UPROPERTY()
    FString Name;

    UPROPERTY()
    FString Arm;

    UPROPERTY()
    FString Resources;

    UPROPERTY()
    FVector2f Position = FVector2f::ZeroVector;

    UPROPERTY()
    int32 DiameterM = 0;

    UPROPERTY()
    int32 Previous = INDEX_NONE;

    UPROPERTY()
    bool bFree = false;

    UPROPERTY()
    bool bHome = false;
};

USTRUCT()
struct FGHGalaxyChart
{
    GENERATED_BODY()

    UPROPERTY()
    uint32 Seed = 0;

    // 获选地形直接移交专服，星图仅复制生成描述。
    TSharedPtr<GH::Planet::FHomeTerrain> Generate(const UWorld& World, TArray<uint8>& SavedWorld);
    void DescribeSites(const UGHWorldCatalogs& Catalogs);

    TOptional<FGHChartPlanet> LandingNode(const FGHPlanetDefinition& Definition) const;

    UPROPERTY()
    TArray<FGHChartPlanet> Planets;

    // 家园独立星位。公共星球直接使用导航节点。
    UPROPERTY()
    TArray<FGHChartPlanet> Homes;

    bool HasTestHome() const { return Homes.ContainsByPredicate([](const auto& Node){ return Node.Id == TEXT("H1"); }); }

    // 运行时加载范围随本次联机发布，不属于持久地形。
    UPROPERTY()
    FGHStreamingRadii Streaming;

    UPROPERTY()
    FGHPlanetGeneration Generation;

    UPROPERTY()
    bool bFailed = false;
};
