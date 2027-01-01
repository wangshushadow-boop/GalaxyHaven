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
    bool IsBoarding() const { return Pending.IsWaiting(GetOwner()); }
    FText Status() const;
    DECLARE_DELEGATE_EightParams(FPortAuthority, UGHPlanetTravel&, const FGHActorIntent&, EGHPortAction, const FString&,
        int32, int32, FGHAssetVersion, int64);
    static FPortAuthority PortAuthority;
private:
    friend class FGHPortAuthority;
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
    bool AtPort(const FGHActorIntent& Intent, bool bRequireGround) const;
    void ScheduleDeparture(const FGHActorIntent& Intent, const FString& Planet, const FGHFlightPlan& Plan, int32 Seconds);
    void Depart(const FGHActorIntent& Intent, const FString& Planet, const FGHFlightPlan& Plan, bool bReady);
    FText Feedback;
    double ReadyAt = 0.;
    // 旧控制期的候船不阻塞新请求，延迟回调也只能结束自己的等待。
    FGHPendingRequest Pending;
};
