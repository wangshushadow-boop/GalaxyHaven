#pragma once

#include "Components/ActorComponent.h"
#include "Action/GHActorIntent.h"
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
    bool IsBoarding() const;
    FText Status() const;
private:
    friend class FGHFarmAuthorityTest;
    friend class FGHFlightRecoveryTest;
    friend class FGHShipPilotTest;
    friend class FGHWorkTransferTest;
    UFUNCTION(Server, Reliable)
    void ServerVisit(const FGHActorIntent& Intent, const FString& Planet, const FGHFlightPlan& Plan);
    UFUNCTION(Server, Reliable)
    void ServerPort(const FGHActorIntent& Intent, EGHPortAction Action, const FString& Target, int32 Material, int32 Quantity,
        const FGHAssetVersion& Assets, int64 Deed);
    UFUNCTION(Client, Reliable)
    void ClientResult(const FGHActorIntent& Intent, const FText& Message);
    UFUNCTION(Client, Reliable)
    void ClientBoarding(const FGHActorIntent& Intent, int32 Seconds);
    void Queue(const FGHActorAuthority& Authority, int32 Seconds, TFunction<void(const FGHActorAuthority&)> Execute);
    bool AtPort(const FGHActorAuthority& Authority, bool bRequireGround) const;
    void ScheduleDeparture(const FGHActorAuthority& Authority, const FString& Planet, const FGHFlightPlan& Plan, int32 Seconds);
    void Depart(const FGHActorAuthority& Authority, const FString& Planet, const FGHFlightPlan& Plan, bool bReady);
    void ResolvePort(const FGHActorAuthority& Authority, EGHPortAction Action, const FString& Target, int32 Material, int32 Quantity,
        FGHAssetVersion Assets, int64 Deed);
    FText Feedback;
    double ReadyAt = 0.;
    // 客户端回执保留发起者。专服的队列还要区分同一角色的不同会话。
    FGHActorIntent Requester;
    bool bWaiting = false;
    FGHActorAuthority Queued;
};
