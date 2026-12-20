#pragma once

#include "CoreMinimal.h"
#include "GameFramework/GameModeBase.h"
#include "GameFramework/PlayerController.h"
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
    UFUNCTION(Server, Reliable)
    void ServerSurfaceReady(int32 Version, uint32 Seed, uint32 CRC);
    void FinishLanding(uint32 CRC);
    void BeginBuildingSync();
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
};
