#pragma once

#include "Components/ActorComponent.h"
#include "Action/GHActorIntent.h"
#include "GHShipComponent.generated.h"

class AGHPlanetCharacter;

// 控制器受理起降。驾驶标记随角色复制给观察者，燃油只随会话同步给船主。
UCLASS()
class GALAXYHAVENGAMEPLAY_API UGHShipComponent final : public UActorComponent
{
    GENERATED_BODY()
public:
    UGHShipComponent();
    void Toggle();

    DECLARE_MULTICAST_DELEGATE_TwoParams(FShipChanged, AGHPlanetCharacter&, bool);
    static FShipChanged Changed;

private:
    friend class FGHShipPilotTest;
    UFUNCTION(Server, Reliable)
    void ServerPilot(const FGHActorIntent& Intent, bool bLaunch, int32 Revision);
    UFUNCTION(Client, Reliable)
    void ClientNotice(const FGHActorIntent& Intent, const FText& Reason);
    void ContinueFlight(FGHActorAuthority Authority, int32 Revision);
    FGHActorAuthority Flight;
    int32 LaunchRevision = 0;
};
