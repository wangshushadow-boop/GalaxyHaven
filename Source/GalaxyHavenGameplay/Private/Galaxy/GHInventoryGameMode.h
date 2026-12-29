#pragma once

#include "CoreMinimal.h"
#include "GameFramework/GameModeBase.h"
#include "GameFramework/PlayerController.h"
#include "Inventory/GHInventoryComponent.h"
#include "Players/GHPlayerSession.h"
#include "Planet/GHPlanetGeneration.h"
#include "GHInventoryGameMode.generated.h"

UCLASS()
class AGHInventoryPlayerController : public APlayerController
{
    GENERATED_BODY()

public:
    AGHInventoryPlayerController();
    virtual void BeginPlay() override;
    virtual void ReceivedPlayer() override;
    virtual void Destroyed() override;
    virtual void EndPlay(const EEndPlayReason::Type Reason) override;
    void RejectLanding(const FText& Reason);

private:
    friend class AGHInventoryGameMode;
    UFUNCTION(Server, Reliable)
    void ServerIdentify(const FString& Ticket, int32 ItemsVersion);
    void Disconnect();
    int32 PlayerSlot = INDEX_NONE;
    FTimerHandle LoginTimer;

    UPROPERTY() TObjectPtr<UGHInventoryComponent> Inventory;
    UPROPERTY() TObjectPtr<UGHPlayerSession> Session;

    void ChooseLanding(bool bTryPeer);
    void BeginRegion(int32 InRegion, FVector FocusCm);
    void PollLanding();
    void ReleaseRegion();
    void StopSync();
    bool LostLandingPeer() const;

    // 区域由专服指定。换区只重置两次区域确认，已追平的世界数据可以继续用。
    int32 LandingRegion = 0;
    int32 LastRegion = 0;
    FVector LandingFocus = FVector::ZeroVector;
    TWeakObjectPtr<class AGHHomeScene> LandingScene;
    TWeakObjectPtr<class AGHPlanetCharacter> LandingPeer;
    FTimerHandle LandingTimer;
    TOptional<uint32> NaturalCRC;
    bool bNaturalVerified = false;
    bool bSyncStarted = false;
    int32 ConfirmedBuild = INDEX_NONE;
    int32 ConfirmedTerrain = INDEX_NONE;
    uint32 ConfirmedBatch = 0;
    uint32 ConfirmedCRC = 0;
    double JoinStart = 0;
    uint32 JoinOutBytes = 0, JoinInBytes = 0, CatchUpOutBytes = 0;

    UFUNCTION(Client, Reliable)
    void ClientLandingRegion(int32 InRegion, FVector FocusCm);
    UFUNCTION(Server, Reliable)
    void ServerSurfaceReady(int32 InRegion, const FGHPlanetGeneration& Generation, uint32 GeometryCRC, uint32 MaterialCRC,
        uint32 LandmarkCRC, uint32 EnvironmentCRC);
    UFUNCTION(Server, Reliable)
    void ServerSceneReady(int32 InRegion, uint32 Batch, uint32 RegionCRC);
    UFUNCTION(Server, Reliable)
    void ServerCancelLanding(int32 InRegion);
    void LandOnSurface();

    UPROPERTY()
    TObjectPtr<class UGHBuildingSync> BuildingSync;

    UFUNCTION(Client, Reliable)
    void ClientLandingFailed(const FText& Reason);
};

struct FGHOfflinePlayer
{
    FGHPlayerInventory Inventory;
    FGHSessionSnapshot Session;
};

struct FGHPlayerSlot
{
    TWeakObjectPtr<AGHInventoryPlayerController> Online;
    TOptional<FGHOfflinePlayer> Offline;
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
    const TMap<int32, FGHPlayerSlot>& PlayerSlots() const { return Players; }

private:
    friend class AGHInventoryPlayerController;
    bool Join(AGHInventoryPlayerController& Player, const FString& Ticket);
    void Leave(AGHInventoryPlayerController& Player);
    TMap<int32, FGHPlayerSlot> Players;
};
