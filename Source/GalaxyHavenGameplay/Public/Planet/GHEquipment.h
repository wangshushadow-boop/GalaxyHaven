#pragma once

#include "Components/ActorComponent.h"
#include "Planet/GHHomeTerrain.h"
#include "GHEquipment.generated.h"

// 角色随身携带的常用装备。建造是单独的临时模式，进入时收起手持物。
UENUM()
enum class EGHHeldItem : uint8 { Empty, Pickaxe, Shovel, Drill, BlockGun, Sword, Bow };

namespace GH::Planet
{
    inline bool CanMelee(EGHHeldItem Item)
    {
        return Item == EGHHeldItem::Empty || Item == EGHHeldItem::Sword;
    }
}

class AGHPlanetCharacter;

UENUM()
enum class EGHWorkGesture : uint8 { None, Pickup, Place, Harvest, Mine, Operate };

// 只同步一次性公共表现。角色生命代次拦截旧化身的迟到包，物品、数量和配方留在个人回执。
USTRUCT()
struct FGHWorkCue
{
    GENERATED_BODY()
    UPROPERTY() EGHWorkGesture Gesture = EGHWorkGesture::None;
    UPROPERTY() int32 Life = 0;
    UPROPERTY() int32 Id = 0;
    UPROPERTY() double Started = 0.;
    UPROPERTY() FVector_NetQuantize Target = FVector::ZeroVector;

    bool IsNew(int32 CurrentLife, int32 LastId) const
    {
        return Gesture != EGHWorkGesture::None && Life == CurrentLife && Id > LastId;
    }
};

// 装备和动作一起复制，避免同一帧换枪并开火时把后坐力播在铲子上。
USTRUCT()
struct FGHHandState
{
    GENERATED_BODY()

    UPROPERTY()
    EGHHeldItem Item = EGHHeldItem::Empty;
    UPROPERTY()
    FVector_NetQuantize Target = FVector::ZeroVector;
    UPROPERTY()
    float Started = -1.f;
    // 最新一次换装、用工具或打断时，已经失效的手势序号上界。
    UPROPERTY()
    int32 GestureBarrier = 0;
};

UCLASS()
class GALAXYHAVENGAMEPLAY_API UGHEquipmentComponent : public UActorComponent
{
    GENERATED_BODY()
public:
    UGHEquipmentComponent();
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
    EGHHeldItem HeldItem() const { return State.Item; }
    bool SetHeld(EGHHeldItem Item);
    uint8 Worn() const { return uint8(WearMask); }
    uint16 Appearance() const { return WearMask; }
    void SetWorn(uint8 Mask, bool bSurvey);

    // 只驱动表现。耐久、材料和地形仍由原来的服务端请求结算。
    void StartUse(FVector Target);
    // 试挥和试射仅播放手持动作，命中仍走原有战斗请求。
    void Practice(FVector Target);
    void StopUse();
    bool GetUse(float& Phase, FVector& Target) const;
    DECLARE_DELEGATE_OneParam(FChanged, AGHPlanetCharacter&);
    FChanged Changed;

    // 仅同步外观。搬运表示建造预览，不占用物品，不参与服务端判定。
    void PreviewCarry(bool bEnable);
    bool IsCarrying() const { return bCarrying; }
    void ShowGesture(EGHWorkGesture Gesture, FVector Target = FVector::ZeroVector);
    EGHWorkGesture GetGesture(float& Age) const;
    int32 GestureId() const { return ActiveCue.Id; }
    FVector GestureTarget() const { return ActiveCue.Target; }
    float GestureDuration() const { return GestureLength; }

private:
    UPROPERTY(Replicated)
    bool bCarrying = false;
    UFUNCTION(Server, Reliable)
    void ServerCarry(bool bEnable);
    UFUNCTION(Server, Reliable)
    void ServerPractice(EGHHeldItem Item, FVector_NetQuantize Target);
    UFUNCTION(NetMulticast, Unreliable)
    void ReceiveGesture(FGHWorkCue Cue);
    int32 GestureSerial = 0;
    FGHWorkCue ActiveCue;
    float GestureLength = 0.f;
    double GestureStart = 0;

    UPROPERTY(ReplicatedUsing=OnRep_Worn)
    uint16 WearMask = 255;
    UFUNCTION()
    void OnRep_Worn();

    UPROPERTY(ReplicatedUsing=OnRep_State)
    FGHHandState State;
    UFUNCTION()
    void OnRep_State(const FGHHandState& Previous);
    double LocalStart = -1.;
};

namespace GH::Planet
{
    inline TOptional<ETool> TerrainTool(EGHHeldItem Item)
    {
        switch (Item)
        {
        case EGHHeldItem::Pickaxe: return ETool::Dig;
        case EGHHeldItem::Shovel: return ETool::Fill;
        case EGHHeldItem::Drill: return ETool::Tunnel;
        default: return {};
        }
    }
}
