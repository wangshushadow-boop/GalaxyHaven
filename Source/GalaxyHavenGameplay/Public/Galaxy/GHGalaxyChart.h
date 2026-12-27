#pragma once

#include "CoreMinimal.h"
#include "GHGalaxyChart.generated.h"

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

    // 仅在本地补入星图，表面生成参数随共享星球单独下发。
    TOptional<uint32> HomeSeed;
};

USTRUCT()
struct FGHGalaxyChart
{
    GENERATED_BODY()

    UPROPERTY()
    uint32 Seed = 0;

    void Generate(const UWorld& World);

    UPROPERTY()
    TArray<FGHChartPlanet> Planets;

    // H1 是本次联调的共享星球，独立于 25 颗公共导航节点。
    UPROPERTY()
    FGHChartPlanet Home;

    UPROPERTY()
    uint32 TerrainSeed = 0;

    UPROPERTY()
    int32 GeneratorVersion = 0;

    UPROPERTY()
    bool bFailed = false;
};
