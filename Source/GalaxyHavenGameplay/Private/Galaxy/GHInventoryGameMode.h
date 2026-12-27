#pragma once

#include "CoreMinimal.h"
#include "GameFramework/GameModeBase.h"
#include "GameFramework/PlayerController.h"
#include "Planet/GHPlanetGeneration.h"
#include "GHInventoryGameMode.generated.h"

UCLASS()
class AGHInventoryPlayerController : public APlayerController
{
    GENERATED_BODY()

public:
    AGHInventoryPlayerController();
    virtual void ReceivedPlayer() override;

private:
    // 本机地表生成完毕后只上报一次初始校验值。
    bool bConfirmed = false;
    void WaitForSurface(AGameStateBase* GameState);
    void ConfirmSurface();

    // 专服先核对同一星球的初始地表，再按地形、建筑、落地的顺序推进。
    bool bRequestedLanding = false;
    double JoinStart = 0;
    uint32 JoinOutBytes = 0, JoinInBytes = 0, CatchUpOutBytes = 0;
    UFUNCTION(Server, Reliable)
    void ServerSurfaceReady(const FGHPlanetGeneration& Generation, uint32 GeometryCRC, uint32 MaterialCRC,
        uint32 LandmarkCRC, uint32 EnvironmentCRC);
    void FinishLanding(uint32 GeometryCRC, uint32 MaterialCRC, uint32 LandmarkCRC, uint32 EnvironmentCRC);
    void LandOnSurface();

    UPROPERTY()
    TObjectPtr<class UGHBuildingSync> BuildingSync;

    UPROPERTY()
    TObjectPtr<class UGHTerrainSync> TerrainSync;

    UFUNCTION(Client, Reliable)
    void ClientLandingFailed(const FText& Reason);
};

UCLASS()
class AGHInventoryGameMode : public AGameModeBase
{
    GENERATED_BODY()

public:
    AGHInventoryGameMode();
    virtual void HandleStartingNewPlayer_Implementation(APlayerController* NewPlayer) override;
    virtual bool PlayerCanRestart_Implementation(APlayerController* Player) override;
    virtual void Logout(AController* Exiting) override;
};
