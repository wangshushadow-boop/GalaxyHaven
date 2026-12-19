#pragma once

#include "Components/ActorComponent.h"
#include "Planet/GHEquipment.h"
#include "GHMountComponent.generated.h"

class AGHPlanetCharacter;

// 每个角色自带一台折叠独轮车。网络移动仍归角色控制，只额外复制骑乘状态。
UCLASS(Config=Game)
class GALAXYHAVENGAMEPLAY_API UGHMountComponent : public UActorComponent
{
    GENERATED_BODY()
public:
    UGHMountComponent();
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
    bool IsMounted() const { return bMounted; }
    float SpeedLimit() const;
    bool CanHoldBow() const;
    bool AllowsBow(FVector Direction) const;
    int32 SeatRevision() const { return SeatSerial; }
    virtual void EndPlay(const EEndPlayReason::Type Reason) override;

    // 由服务端动作裁决入口调用。非正常下马仅用于倒地或退出等强制中断。
    bool TryMount();
    bool TryDismount();
    void ForceDismount();
    // 座位随载具失效，组件仍属于角色，继续负责复制和拦截旧请求。
    void DestroySeat();
    bool HasSeat() const { return !bSeatDestroyed; }

    DECLARE_MULTICAST_DELEGATE_TwoParams(FMountChanged, AGHPlanetCharacter&, bool);
    static FMountChanged Changed;

private:
    friend class FGHArcheryTest;
    UPROPERTY(Config) bool bHandsFree = false;
    UPROPERTY(Config) EGHHeldItem SeatWeapon = EGHHeldItem::Empty;
    UPROPERTY(Replicated) bool bSeatDestroyed = false;
    UPROPERTY(Replicated) int32 SeatSerial = 0;
    UPROPERTY(ReplicatedUsing=OnRep_Mounted)
    bool bMounted = false;
    UFUNCTION()
    void OnRep_Mounted();
    bool CanSwitch() const;
};
