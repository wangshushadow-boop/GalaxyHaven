#pragma once

#include "Components/ActorComponent.h"
#include "GHSwordGuard.generated.h"

class AGHPlanetCharacter;

// 仅本人需要把这次右键按压与专服受理的动作帧对应起来。序号为零表示拒绝。
USTRUCT()
struct FGHGuardReceipt
{
    GENERATED_BODY()
    UPROPERTY() int32 Press = 0;
    UPROPERTY() int32 Serial = 0;
};

// 与攻击命令同挂在控制器上，保持可靠消息顺序。只有当前角色能够举剑或松防。
UCLASS()
class GALAXYHAVENGAMEPLAY_API UGHSwordGuard : public UActorComponent
{
    GENERATED_BODY()
public:
    UGHSwordGuard();
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
    int32 BeginSwordGuard(AGHPlanetCharacter& Fighter);
    void EndSwordGuard(AGHPlanetCharacter& Fighter, int32 Press, int32 Life, uint8 Entry, uint32 Control);
    const FGHGuardReceipt& LastGuard() const { return GuardReceipt; }

private:
    UFUNCTION(Server, Reliable) void ServerSwordGuard(AGHPlanetCharacter* Fighter, bool bRaised, int32 Press, int32 ExpectedLife, uint8 Entry, uint32 Control);
    UPROPERTY(Replicated) FGHGuardReceipt GuardReceipt;
    int32 GuardSequence = 0;
};
