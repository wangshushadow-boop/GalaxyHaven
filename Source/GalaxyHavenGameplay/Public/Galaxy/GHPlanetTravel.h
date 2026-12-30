#pragma once

#include "Components/ActorComponent.h"
#include "GHPlanetTravel.generated.h"

// 星图只提交目的地编号。端口、凭据、玩家交接和落地全部由专服与控制器负责。
UCLASS()
class GALAXYHAVENGAMEPLAY_API UGHPlanetTravel final : public UActorComponent
{
    GENERATED_BODY()
public:
    UGHPlanetTravel();
    void Visit(const FString& Planet);
    const FText& Status() const { return Feedback; }
private:
    friend class FGHFlightRecoveryTest;
    UFUNCTION(Server, Reliable)
    void ServerVisit(const FString& Planet);
    UFUNCTION(Client, Reliable)
    void ClientRefused(const FText& Reason);
    void Depart(const FString& Planet);
    FText Feedback;
    bool bWaiting = false;
    bool bLaunching = false;
};
