#pragma once

#include "Components/ActorComponent.h"
#include "Galaxy/GHPlayerIdentity.h"
#include "Galaxy/GHTransit.h"
#include "GHPlanetTravel.generated.h"

UCLASS()
class GALAXYHAVENGAMEPLAY_API UGHPlanetTravel final : public UActorComponent
{
    GENERATED_BODY()
public:
    UGHPlanetTravel();
    void Visit(const FString& Planet, EGHRoute Route = EGHRoute::Shuttle);
    void Port(EGHPortAction Action, const FString& Target, int32 Material = INDEX_NONE, int32 Quantity = 0);
    bool IsBoarding() const { return bWaiting || bLaunching; }
    FText Status() const;
private:
    friend class FGHFlightRecoveryTest;
    friend class FGHShipPilotTest;
    UFUNCTION(Server, Reliable)
    void ServerVisit(const FString& Planet, const FGHFlightPlan& Plan);
    UFUNCTION(Server, Reliable)
    void ServerPort(EGHPortAction Action, const FString& Target, int32 Material, int32 Quantity,
        const FGHAssetVersion& Assets, int64 Deed);
    UFUNCTION(Client, Reliable)
    void ClientResult(const FText& Message);
    UFUNCTION(Client, Reliable)
    void ClientBoarding(int32 Seconds);
    bool AtPort(bool bRequireGround) const;
    void ScheduleDeparture(const FString& Planet, const FGHFlightPlan& Plan, int32 Seconds);
    void Depart(const FString& Planet, const FGHFlightPlan& Plan, bool bReady);
    void ResolvePort(EGHPortAction Action, const FString& Target, int32 Material, int32 Quantity,
        FGHAssetVersion Assets, int64 Deed);
    FText Feedback;
    double ReadyAt = 0.;
    bool bWaiting = false;
    bool bLaunching = false;
};
