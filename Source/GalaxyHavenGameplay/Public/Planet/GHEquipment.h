#pragma once

#include "Components/ActorComponent.h"
#include "Inventory/GHBagSlots.h"
#include "Planet/GHHomeTerrain.h"
#include "GHEquipment.generated.h"

// 角色随身携带的常用装备。建造是单独的临时模式，进入时收起手持物。
UENUM()
enum class EGHHeldItem : uint8 { Empty, Pickaxe, Shovel, Drill, BlockGun, Sword, Bow, Firearm };

namespace GH::Planet
{
    inline bool IsRanged(EGHHeldItem Item)
    {
        return Item == EGHHeldItem::Bow || Item == EGHHeldItem::Firearm;
    }

    inline bool CanMelee(EGHHeldItem Item)
    {
        return Item == EGHHeldItem::Empty || Item == EGHHeldItem::Sword;
    }
}

class AGHPlanetCharacter;
class AGHBeast;
namespace GH::FirearmTest { struct FRun; }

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
    // 多种装备可以共享相同动作，换装和外观还需要实际物品编号。
    UPROPERTY()
    uint8 Entry = uint8(GH::Pack::EEntry::Empty);
    UPROPERTY()
    FVector_NetQuantize Target = FVector::ZeroVector;
    UPROPERTY()
    float Started = -1.f;
    UPROPERTY() bool bReload = false;
    // 开火或装填时锁定时长。观战端按同一时长播放，不受中途调参影响。
    UPROPERTY() float GunSeconds = 0.f;
    UPROPERTY() FVector_NetQuantizeNormal GunSight = FVector::ZeroVector;
    // 最新一次换装、用工具或打断时，已经失效的手势序号上界。
    UPROPERTY()
    int32 GestureBarrier = 0;
};

UENUM()
enum class EGHBowBlock : uint8 { None, Busy, Expired, Angle, Seat, Empty, Cooldown };

// 连续瞄准只传方向。按压编号、开始时间和发射序号可从一次状态复制恢复。
USTRUCT()
struct FGHBowPose
{
    GENERATED_BODY()
    UPROPERTY() int32 Request = 0;
    UPROPERTY() double Start = 0;
    UPROPERTY() float Duration = 0;
    UPROPERTY() FVector_NetQuantizeNormal Direction = FVector::ForwardVector;
    UPROPERTY() double FiredAt = -1.;
    UPROPERTY() float Strength = 0;
    // 仅公开是否还能搭箭以及本次射击的冷却终点，箭袋数量仍只复制给持有人。
    UPROPERTY() bool bHasArrow = true;
    UPROPERTY() double ReadyAt = 0.;
};

UCLASS()
class GALAXYHAVENGAMEPLAY_API UGHEquipmentComponent : public UActorComponent
{
    GENERATED_BODY()
public:
    UGHEquipmentComponent();
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
    EGHHeldItem HeldItem() const { return State.Item; }
    uint8 HeldEntry() const { return State.Entry; }
    bool SetHeld(EGHHeldItem Item);
    bool SetHeldEntry(uint8 Entry);
    bool CanEquip(EGHHeldItem Item) const;

    void UseFirearm(FVector Direction, bool bReload = false);
    DECLARE_MULTICAST_DELEGATE_ThreeParams(FOnSurfaceHit, AGHPlanetCharacter&, FVector, FVector);
    static FOnSurfaceHit SurfaceHit;
    int32 MagazineSize() const;
    int32 Rounds() const;
    bool Reloading() const;
    void AimFirearm(FVector Direction);
    FVector GunSight() const { return State.GunSight; }

    bool BeginBow(FVector Direction);
    void AimBow(FVector Direction);
    void ReleaseBow(FVector Direction);
    void CancelBow(EGHBowBlock Block = EGHBowBlock::None);
    bool DrawingBow() const { return Bow.Request > 0; }
    float BowCharge() const;
    FVector BowDirection() const { return Bow.Direction; }
    // 右键尚未拉弦时的本地举弓，不启动射击、扣箭或发送方向包。
    void PreviewBow(FVector Direction, float Weight, FVector Point = FVector::ZeroVector)
    {
        Sight = Direction;
        SightWeight = Weight;
        SightPoint = Point;
    }
    const FVector* BowSightPoint() const { return Sight.IsNearlyZero() ? nullptr : &SightPoint; }
    float BowSightWeight() const { return SightWeight; }
    FVector BowPoseDirection() const { return SightWeight > 0 && !DrawingBow() ? Sight : FVector(Bow.Direction); }
    int32 BowShots() const { return Shots; }
    int32 BowRequest() const { return Bow.Request; }
    bool ArrowReady() const;
    double BowRemaining() const;
    double BowCooldown() const;
    double BowDrawWait() const;
    FText BowNotice() const;
    void NotifyBow(const FText& Message);
    FVector BowOrigin() const;
    FVector SightDirection(FVector Eye, FVector Aim, AGHBeast** OutHit = nullptr, FVector* OutPoint = nullptr) const;
    // 释放与取消共用同一可靠通道，重复或过期编号不再生效。
    UFUNCTION(Server, Reliable)
    void ServerEndBow(int32 Request, bool bShoot, FVector_NetQuantizeNormal Direction);
    uint8 Worn() const { return uint8(WearMask); }
    uint16 Appearance() const { return WearMask; }
    void SetWorn(uint8 Mask, bool bSurvey);

    // 只驱动表现。耐久、材料和地形仍由原来的服务端请求结算。
    void StartUse(FVector Target);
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
    friend class FGHArcheryTest;
    friend class FGHDebugCombatTest;
    friend struct GH::FirearmTest::FRun;
    friend class AGHArrow;
    friend class UGHInventoryComponent;
    FText Notice;
    double NoticeUntil = 0.;
    UFUNCTION(Server, Reliable)
    void ServerBeginBow(int32 Request, int32 Life, int32 Seat, FVector_NetQuantizeNormal Direction);
    UFUNCTION(Server, Unreliable)
    void ServerAimBow(int32 Request, uint16 Sample, FVector_NetQuantizeNormal Direction);
    UFUNCTION(Client, Reliable)
    void ClientRejectBow(int32 Request, EGHBowBlock Block);
    UPROPERTY(ReplicatedUsing=OnRep_Bow) FGHBowPose Bow;
    UFUNCTION() void OnRep_Bow(const FGHBowPose& Previous);
    UPROPERTY(Replicated) int32 Shots = 0;

    struct FBowRules
    {
        int32 Power = 0, Bonus = 0;
        float Speed = 0, Range = 0, Radius = 0, Height = 0;
        double Interval = 0, Timeout = 0, AimPeriod = 0;
        float StaySeconds = 0;
    };
    FBowRules BowRules;
    int32 LastRequest = 0, DrawLife = 0, DrawSeat = 0;
    uint16 AimSample = 0;
    double NextAim = 0, NextShot = 0, ReleasedAt = -1.;
    FVector SentDirection = FVector::ZeroVector;
    FVector Sight = FVector::ZeroVector;
    FVector SightPoint = FVector::ZeroVector;
    float SightWeight = 0.f;
    FTimerHandle DrawWatch;
    void CheckDraw();
    EGHBowBlock DrawBlock(FVector Direction) const;
    void StartDraw(int32 Request, FVector Direction);
    bool Shoot(FVector Direction);

    // 弹匣归角色，按枪型保存，收起或交换枪械都不清空已用弹数。
    UPROPERTY(Replicated) uint8 Spent[3] = {};
    FTimerHandle ReloadTimer;
    double NextFire = 0., NextSight = 0.;
    uint32 GunRequest = 0;
    int32 GunShots = 0;
    float GunDuration() const { return State.GunSeconds; }
    bool CanUseFirearm(uint8 Entry, int32 Life) const;
    bool AllowsShot(FVector Direction) const;
    void StartFirearm(FVector Direction, bool bReload);
    void QueueAutoReload();
    void AutoReload(uint8 Entry, int32 Life);
    void StartReload(uint8 Entry, int32 Life);
    void FinishReload(uint8 Entry, int32 Life);
    UFUNCTION(Client, Reliable)
    void ClientAutoReload(uint8 Entry, int32 Life, float Started, float Duration);
    UFUNCTION(Server, Reliable)
    void ServerFirearm(uint8 Entry, int32 Life, uint32 Request, bool bReload, FVector_NetQuantizeNormal Direction);
    UFUNCTION(NetMulticast, Unreliable)
    void MulticastSurfaceHit(AActor* Moving, FVector_NetQuantize10 Point, FVector_NetQuantizeNormal Normal);
    UFUNCTION(Client, Reliable)
    void ClientRejectFirearm(uint32 Request);
    UFUNCTION(Server, Unreliable)
    void ServerGunSight(uint8 Entry, FVector_NetQuantizeNormal Direction);

    UPROPERTY(Replicated)
    bool bCarrying = false;
    UFUNCTION(Server, Reliable)
    void ServerCarry(bool bEnable);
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
        case EGHHeldItem::Shovel: return ETool::Fill;
        case EGHHeldItem::Drill: return ETool::Dig;
        default: return {};
        }
    }
}
