#pragma once

#include "CoreMinimal.h"
#include "Planet/GHPlanetGeneration.h"
#include "GHGalaxyChart.generated.h"

namespace GH::Planet { class FHomeTerrain; }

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

    // H1 为补入的家园节点。可登陆的星球由 Generation.PlanetId 指定。
    bool bHome = false;
};

USTRUCT()
struct FGHGalaxyChart
{
    GENERATED_BODY()

    UPROPERTY()
    uint32 Seed = 0;

    // 获选地形直接移交专服，星图仅复制生成描述。
    TSharedPtr<GH::Planet::FHomeTerrain> Generate(const UWorld& World);

    UPROPERTY()
    TArray<FGHChartPlanet> Planets;

    // 仅 H1 需要独立星位。A1 复用公共导航节点。
    UPROPERTY()
    FVector2f HomePosition = FVector2f::ZeroVector;

    UPROPERTY()
    FGHPlanetGeneration Generation;

    UPROPERTY()
    bool bFailed = false;
};
