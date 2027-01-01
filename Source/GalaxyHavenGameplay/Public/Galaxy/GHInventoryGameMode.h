#pragma once

#include "CoreMinimal.h"
#include "GameFramework/GameModeBase.h"
#include "GameFramework/PlayerController.h"
#include "Galaxy/GHPlayerIdentity.h"
#include "Galaxy/GHPlayerHandoff.h"
#include "Inventory/GHInventoryComponent.h"
#include "Players/GHPlayerSession.h"
#include "GHInventoryGameMode.generated.h"

UCLASS()
class GALAXYHAVENGAMEPLAY_API AGHInventoryPlayerController : public APlayerController
{
    GENERATED_BODY()

public:
    AGHInventoryPlayerController();
    virtual void BeginPlay() override;
    virtual void ReceivedPlayer() override;
    virtual void Destroyed() override;
    virtual void EndPlay(const EEndPlayReason::Type Reason) override;
    int32 AuthenticatedSlot() const { return Handoff.SlotId; }
    DECLARE_DELEGATE_RetVal_FourParams(bool, FSave, AGHInventoryPlayerController&,
        const FGHInventorySnapshot&, const FGHJournal&, bool);
    static FSave Persist;
    bool WriteCharacter(const FGHInventorySnapshot& Bag, const FGHJournal& Journal, bool bForce);
    bool SaveCharacter(bool bLeaving = false);
    void RejectLanding(const FText& Reason);

private:
    friend class AGHInventoryGameMode;
    friend class UGHPlanetLanding;
    friend struct FGHPlayerHandoff;
    FGHPlayerHandoff Handoff{*this};
    friend class FGHPlayerAuthority;
    friend class UGHPlanetTravel;
    friend class UGHHomeComponent;
    friend class UGHCommerceComponent;
    friend class UGHCoopComponent;
    friend class FGHHomeAuthority;
    friend class FGHCommerceAuthority;
    friend class FGHCoopAuthority;
    friend class FGHPortAuthority;
    void MarkCharacterSaved(const FGHInventorySnapshot& Bag, const FGHJournal& Journal);
    void PublishSettlement(FGHCharacterRecord&& Saved);
    void PublishSettlement(FGHInventorySnapshot&& Bag, const FGHJournal& Journal);
    FGHAssetVersion AssetVersion() const;
    const AGHPlanetCharacter* ResolveOperator(const FGHActorIntent& Actor) const;
    bool AtService(const FGHActorIntent& Actor) const;
    bool CanCommitService(const FGHActorIntent& Actor, FGHAssetVersion Expected) const;
    UFUNCTION(Server, Reliable)
    void ServerIdentify(const FString& Ticket, int32 ItemsVersion);
    void Disconnect();
    void AfterSimulation(UWorld* World, ELevelTick TickType, float Delta);
    FGHAssetVersion SavedAssets;
    FGHAmmunition SavedAmmo;
    double NextClockSave = 0., NextHomeCheck = 0.;
    bool bWriteFailed = false;
    FTimerHandle LoginTimer;

    UPROPERTY() TObjectPtr<UGHInventoryComponent> Inventory;
    UPROPERTY() TObjectPtr<UGHPlayerSession> Session;
    UPROPERTY() TObjectPtr<class UGHPlanetLanding> Landing;

    UFUNCTION(Server, Reliable)
    void ServerCancelLanding(int32 InRegion);
    UFUNCTION(Client, Reliable)
    void ClientLandingFailed(const FText& Reason);
};

UCLASS()
class GALAXYHAVENGAMEPLAY_API AGHInventoryGameMode : public AGameModeBase
{
    GENERATED_BODY()

public:
    AGHInventoryGameMode();
    virtual FString InitNewPlayer(APlayerController* NewPlayerController, const FUniqueNetIdRepl& UniqueId,
        const FString& Options, const FString& Portal) override;
    virtual void HandleStartingNewPlayer_Implementation(APlayerController* NewPlayer) override;
    virtual bool PlayerCanRestart_Implementation(APlayerController* Player) override;
    virtual void Logout(AController* Exiting) override;
};
