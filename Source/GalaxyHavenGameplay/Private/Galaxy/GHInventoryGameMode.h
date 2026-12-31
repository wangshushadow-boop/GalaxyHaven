#pragma once

#include "CoreMinimal.h"
#include "GameFramework/GameModeBase.h"
#include "GameFramework/PlayerController.h"
#include "Galaxy/GHPlayerIdentity.h"
#include "Galaxy/GHTransit.h"
#include "Inventory/GHInventoryComponent.h"
#include "Players/GHPlayerSession.h"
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
    bool CommitLanding();
    void ReturnToHub();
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
    void PublishSettlement(FGHCharacterRecord&& Saved);
    void PublishSettlement(FGHInventorySnapshot&& Bag, const FGHJournal& Journal);
    FGHAssetVersion AssetVersion() const;
    bool AtService() const;
    bool CanCommitService(FGHAssetVersion Expected) const;
    FGHAssetVersion SavedAssets;
    FGHAmmunition SavedAmmo;
    double NextClockSave = 0., NextHomeCheck = 0.;
    bool bWriteFailed = false;
    int32 PlayerSlot = INDEX_NONE;
    FGuid FlightId;
    TOptional<FGHFlightPlan> FlightPlan;
    FTimerHandle LoginTimer;

    UPROPERTY() TObjectPtr<UGHInventoryComponent> Inventory;
    UPROPERTY() TObjectPtr<UGHPlayerSession> Session;
    UPROPERTY() TObjectPtr<class UGHPlanetLanding> Landing;

    void Transfer(const FString& Planet, int32 Port, TOptional<FGHFlightPlan> Plan = {});
    UFUNCTION(Server, Reliable)
    void ServerCancelLanding(int32 InRegion);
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
