#pragma once

#include "Components/ActorComponent.h"
#include "Engine/TimerHandle.h"
#include "Galaxy/GHLandingDeadline.h"
#include "Planet/GHPlanetGeneration.h"
#include "GHPlanetLanding.generated.h"

// 每条玩家连接独立核对天然地形、现场快照和安全落点。落地后建筑同步继续运行。
UCLASS()
class UGHPlanetLanding final : public UActorComponent
{
    GENERATED_BODY()

public:
    UGHPlanetLanding();
    void MeasureJoin();
    void Start(double FlightDeadline = 0.);
    void Stop();
    int32 Region() const { return LandingRegion; }
    bool CanCommit() const;

private:
    friend class FGHFlightRecoveryTest;
    void BeginRegion(int32 InRegion, FVector FocusCm);
    void PollLanding();
    void ReleaseRegion();
    void LandOnSurface();

    UFUNCTION(Client, Reliable)
    void ClientLandingRegion(int32 InRegion, FVector FocusCm);
    UFUNCTION(Server, Reliable)
    void ServerSurfaceReady(int32 InRegion, const FGHPlanetGeneration& Generation, uint32 GeometryCRC, uint32 MaterialCRC,
        uint32 LandmarkCRC, uint32 EnvironmentCRC);
    UFUNCTION(Server, Reliable)
    void ServerSceneReady(int32 InRegion, uint32 Batch, uint32 RegionCRC);

    GH::Transit::FLandingDeadline Deadline;
    int32 LandingRegion = 0;
    int32 LastRegion = 0;
    FVector LandingFocus = FVector::ZeroVector;
    TWeakObjectPtr<class AGHHomeScene> LandingScene;
    FTimerHandle LandingTimer;
    TOptional<uint32> NaturalCRC;
    int32 ConfirmedBuild = INDEX_NONE;
    int32 ConfirmedTerrain = INDEX_NONE;
    uint32 ConfirmedBatch = 0;
    uint32 ConfirmedCRC = 0;
    double JoinStart = 0.;
    uint32 JoinOutBytes = 0, JoinInBytes = 0, CatchUpOutBytes = 0;
};
