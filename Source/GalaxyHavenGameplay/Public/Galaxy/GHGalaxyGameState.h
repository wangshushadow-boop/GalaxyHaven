#pragma once

#include "CoreMinimal.h"
#include "GameFramework/GameStateBase.h"
#include "GHGalaxyGameState.generated.h"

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
    void PublishChart();

private:
    UPROPERTY(Replicated)
    FGHGalaxyChart Chart;
};
