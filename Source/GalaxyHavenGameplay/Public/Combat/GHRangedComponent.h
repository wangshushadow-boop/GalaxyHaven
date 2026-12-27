#pragma once

#include "CoreMinimal.h"
#include "Combat/GHArrowEffect.h"
#include "Components/ActorComponent.h"
#include "Engine/NetSerialization.h"
#include "Engine/TimerHandle.h"
#include "GHRangedComponent.generated.h"

class AGHPlanetCharacter;
class AGHBeast;
class UGHInventoryComponent;
namespace GH::Pack { struct FRangedProfile; }
namespace gametools::combat { struct Magazine; }
namespace GH::FirearmTest { struct FRun; }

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

struct FGHMagazineView
{
    int32 Rounds, Capacity;
    bool bCanReload, bHasReserve;
};

// 装备和枪械姿态可能先后到达，只有编号与当前手持物一致时才播放。
USTRUCT()
struct FGHFirearmPose
{
    GENERATED_BODY()
    UPROPERTY() uint8 Entry = 0;
    UPROPERTY() bool bReload = false;
    UPROPERTY() float Started = -1.f;
    UPROPERTY() float Duration = 0.f;
    UPROPERTY() FVector_NetQuantize Target = FVector::ZeroVector;
    UPROPERTY() FVector_NetQuantizeNormal Sight = FVector::ZeroVector;
};

UCLASS()
class GALAXYHAVENGAMEPLAY_API UGHRangedComponent : public UActorComponent
{
    GENERATED_BODY()
public:
    UGHRangedComponent();
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
    bool GetUse(float& Phase, FVector& Target) const;

    void Reload();
    void UseFirearm(FVector Direction, bool bReload = false);
    DECLARE_MULTICAST_DELEGATE_ThreeParams(FOnSurfaceHit, AGHPlanetCharacter&, FVector, FVector);
    static FOnSurfaceHit SurfaceHit;
    FGHMagazineView MagazineView() const;
    bool Reloading() const;
    void AimFirearm(FVector Direction);
    FVector GunSight() const;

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
    void SetArrowAvailability(bool bHasArrow);
    bool ArrowReady() const;
    double BowRemaining() const;
    double BowCooldown() const;
    double BowDrawWait() const;
    FText BowNotice() const;
    void NotifyBow(const FText& Message);
    FVector ShotOrigin() const;
    FVector SightDirection(FVector Eye, FVector Aim, AGHBeast** OutHit = nullptr, FVector* OutPoint = nullptr) const;
    // 释放与取消共用同一可靠通道，重复或过期编号不再生效。
    UFUNCTION(Server, Reliable)
    void ServerEndBow(int32 Request, bool bShoot, FVector_NetQuantizeNormal Direction);
    UFUNCTION(Server, Reliable)
    void ServerMakeArrows(int32 ExpectedRevision);

private:
    virtual void InitializeComponent() override;
    void Equipped(const UGHInventoryComponent& Bag);
    void StopUse();
    AGHPlanetCharacter& Character() const;
    UFUNCTION(Client, Reliable)
    void ClientRefill(const FText& Message);

    friend class FGHArcheryTest;
    friend class FGHDebugCombatTest;
    friend struct GH::FirearmTest::FRun;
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
        FGHArrowEffect Effect;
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

    UGHInventoryComponent* Inventory() const;
    const GH::Pack::FRangedProfile* RangedProfile() const;
    FVector ShotOrigin(const GH::Pack::FRangedProfile* Profile) const;
    bool AllowsShot(FVector Direction, const GH::Pack::FRangedProfile* Profile) const;

    // 弹匣归角色，按枪型保存，收起或交换枪械都不清空已用弹数。
    UPROPERTY(Replicated) uint8 Spent[3] = {};
    UPROPERTY(ReplicatedUsing=OnRep_Firearm)
    FGHFirearmPose Firearm;
    UFUNCTION()
    void OnRep_Firearm(const FGHFirearmPose& Previous);
    double LocalStart = -1.;
    FTimerHandle ReloadTimer;
    double NextFire = 0., NextSight = 0.;
    uint32 GunRequest = 0;
    int32 GunShots = 0;
    float GunDuration() const { return Firearm.Duration; }
    gametools::combat::Magazine ReadMagazine(const GH::Pack::FRangedProfile* Gun, const UGHInventoryComponent* Bag) const;
    UGHInventoryComponent* ValidateFirearm(uint8 Entry, int32 Life) const;
    FVector StartFirearm(const GH::Pack::FRangedProfile& Gun, FVector Direction, bool bReload);
    void QueueAutoReload(const gametools::combat::Magazine& Magazine);
    void AutoReload(uint8 Entry, int32 Life);
    void StartReload(const GH::Pack::FRangedProfile& Gun, uint8 Entry, int32 Life);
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
};
