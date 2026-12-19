#pragma once

#include "Components/ActorComponent.h"
#include "GHMountComponent.generated.h"

class AGHPlanetCharacter;

// 每个角色自带一台折叠独轮车。网络移动仍归角色控制，只额外复制骑乘状态。
UCLASS()
class GALAXYHAVENGAMEPLAY_API UGHMountComponent : public UActorComponent
{
    GENERATED_BODY()
public:
    UGHMountComponent();
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
    bool IsMounted() const { return bMounted; }
    float SpeedLimit() const { return 1050.f; }

    // 由服务端动作裁决入口调用。非正常下马仅用于倒地或退出等强制中断。
    bool TryMount();
    bool TryDismount();
    void ForceDismount();

    DECLARE_MULTICAST_DELEGATE_TwoParams(FMountChanged, AGHPlanetCharacter&, bool);
    static FMountChanged Changed;

private:
    UPROPERTY(ReplicatedUsing=OnRep_Mounted)
    bool bMounted = false;
    UFUNCTION()
    void OnRep_Mounted();
    bool CanSwitch() const;
};
