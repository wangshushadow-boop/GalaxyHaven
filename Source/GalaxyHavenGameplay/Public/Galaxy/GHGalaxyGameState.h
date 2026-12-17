#pragma once

#include "CoreMinimal.h"
#include "GameFramework/GameStateBase.h"
#include "Building/GHHomeBuilding.h"
#include "GHGalaxyGameState.generated.h"

namespace GH::Planet { class FHomeTerrain; }

// 仅发布公共导航数据。上游索引指向本次快照中的上一站，主星没有上一站。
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

    // 以下字段只用于单机家园，公共星图不传输地表种子。
    TOptional<uint32> HomeSeed;
};

USTRUCT()
struct FGHGalaxyChart
{
    GENERATED_BODY()

    UPROPERTY()
    uint32 Seed = 0;

    UPROPERTY()
    TArray<FGHChartPlanet> Planets;

    UPROPERTY()
    bool bFailed = false;
};

UCLASS()
class GALAXYHAVENGAMEPLAY_API AGHGalaxyGameState : public AGameStateBase
{
    GENERATED_BODY()

public:
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
    const FGHGalaxyChart& GetChart() const { return Chart; }
    const TOptional<FGHChartPlanet>& GetLocalHome() const { return LocalHome; }
    TSharedPtr<const GH::Planet::FHomeTerrain> GetHomeTerrain() const { return HomeTerrain; }
    const TArray<GH::Building::FPiece>& GetHomePieces() const { return HomePieces; }
    void PublishChart();
    void RefreshFootings(FVector Center, const TArray<FIntVector>& Dirty);

private:
    friend class AGHPlanetCharacter;
    friend class UGHBuildingBox;
    void ReleasePiece(int32 Index);
    void ResolveSupports(const FTransform& Floor);
    friend class FGHHomeTest;
    friend class FGHBuildTest;
    TSharedPtr<GH::Planet::FHomeTerrain> HomeTerrain;
    TArray<GH::Building::FPiece> HomePieces;
    TOptional<FGHChartPlanet> LocalHome;

    UPROPERTY(Replicated)
    FGHGalaxyChart Chart;
};
