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
    int32 AuthenticatedSlot() const { return PlayerSlot; }
    bool WriteCharacter(const FGHInventorySnapshot& Bag, const FGHJournal& Journal, bool bForce);
    bool SaveCharacter(bool bForce = false);
    void RejectLanding(const FText& Reason);

private:
    friend class AGHInventoryGameMode;
    friend class UGHPlanetTravel;
    friend class UGHHomeComponent;
    friend class UGHCommerceComponent;
    friend class UGHCoopComponent;
    UFUNCTION(Server, Reliable)
    void ServerIdentify(const FString& Ticket, int32 ItemsVersion);
    void Disconnect();
    void AfterSimulation(UWorld* World, ELevelTick TickType, float Delta);
    void MarkCharacterSaved(const FGHInventorySnapshot& Bag, const FGHJournal& Journal);
    int32 SavedJournal = 0, SavedBag = 0, SavedLayout = 0;
    FGHAmmunition SavedAmmo;
    double NextClockSave = 0., NextHomeCheck = 0.;
    bool bWriteFailed = false;
    int32 PlayerSlot = INDEX_NONE;
    FGuid FlightId;
    TOptional<FGHFlightPlan> FlightPlan;
    double FlightDeadline = 0.;
    FTimerHandle LoginTimer;

    UPROPERTY() TObjectPtr<UGHInventoryComponent> Inventory;
    UPROPERTY() TObjectPtr<UGHPlayerSession> Session;

    void Transfer(const FString& Planet, int32 Port, TOptional<FGHFlightPlan> Plan = {});
    void ReturnToHub();
    void ChooseLanding();
    void BeginRegion(int32 InRegion, FVector FocusCm);
    void PollLanding();
    void ReleaseRegion();
    void StopSync();

    // 区域由专服指定。换区只重置两次区域确认，已追平的世界数据可以继续用。
    int32 LandingRegion = 0;
    int32 LastRegion = 0;
    FVector LandingFocus = FVector::ZeroVector;
    TWeakObjectPtr<class AGHHomeScene> LandingScene;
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

UCLASS()
class AGHInventoryGameMode : public AGameModeBase
{
    GENERATED_BODY()

public:
    AGHInventoryGameMode();
    virtual FString InitNewPlayer(APlayerController* NewPlayerController, const FUniqueNetIdRepl& UniqueId,
        const FString& Options, const FString& Portal) override;
    virtual void HandleStartingNewPlayer_Implementation(APlayerController* NewPlayer) override;
    virtual bool PlayerCanRestart_Implementation(APlayerController* Player) override;
    virtual void Logout(AController* Exiting) override;
    FString CheckOfflineLimits(int32 Wood, int32 Material) const;

private:
    friend class AGHInventoryPlayerController;
    FText Join(AGHInventoryPlayerController& Player, const FString& Ticket);
    FText FinishJoin(AGHInventoryPlayerController& Player);
    bool Leave(AGHInventoryPlayerController& Player);
};
