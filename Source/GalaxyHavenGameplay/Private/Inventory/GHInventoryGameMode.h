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
    void WaitForSurface(AGameStateBase* GameState);
    void ConfirmSurface();
    bool bConfirmed = false;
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
