#pragma once

#include "CoreMinimal.h"
#include "Combat/GHArrowEffect.h"
#include "Action/GHActorIntent.h"
#include "Components/ActorComponent.h"
#include "Engine/NetSerialization.h"
#include "Engine/TimerHandle.h"
#include "GHRangedComponent.generated.h"

class AGHPlanetCharacter;
class UGHInventoryComponent;
struct FGHAmmunition;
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
    UPROPERTY() bool bHasArrow = false;
    UPROPERTY() double ReadyAt = 0.;
};

struct FGHMagazineView
{
    int32 Rounds, Capacity;
    bool bCanReload, bHasReserve;
};

// 只在接管和复活时同步给持有者，时间为专服世界时钟上的冷却终点。
USTRUCT()
struct FGHRangedRecovery
{
    GENERATED_BODY()
    UPROPERTY() FGHActionEpoch Epoch;
    UPROPERTY() double BowUntil = 0.;
    UPROPERTY() double GunUntil = 0.;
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
    UPROPERTY() FVector_NetQuantize10 Target = FVector::ZeroVector;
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

    void ResetControl(bool bSameOwner);
    void LoseControl();
    void Reload();
    void UseFirearm(FVector TargetPoint, bool bReload = false);
    DECLARE_MULTICAST_DELEGATE_ThreeParams(FOnSurfaceHit, AGHPlanetCharacter&, FVector, FVector);
    static FOnSurfaceHit SurfaceHit;
    FGHMagazineView MagazineView() const;
    bool Reloading() const;
    void AimFirearm(FVector Direction);
    FVector GunSight() const;

    bool BeginBow(FVector Direction);
    void AimBow(FVector Direction);
    void ReleaseBowAt(FVector TargetPoint);
    void CancelBow(EGHBowBlock Block = EGHBowBlock::None);
    bool DrawingBow() const { return Bow.Request > 0; }
    float BowCharge() const;
    FVector BowDirection() const { return Bow.Direction; }
    // 握点与逻辑出箭点不同，共用一个世界点，各自计算朝向。
    void PreviewBow(TOptional<FVector> Point, float Weight)
    {
        SightPoint = Point;
        SightWeight = Point ? Weight : 0.f;
    }
    const FVector* BowSightPoint() const { return SightPoint.GetPtrOrNull(); }
    float BowSightWeight() const { return SightWeight; }
    FVector BowPoseDirection() const
    {
        return SightWeight > 0 && !DrawingBow() ? ShotDirection(*SightPoint) : FVector(Bow.Direction);
    }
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
    // 按准星选定世界点。起拉与举枪只同步姿态方向，真正发射时从当前出射点重新计算。
    TOptional<FVector> ResolveSightPoint(FVector Eye, FVector Aim, AActor** OutHit = nullptr) const;
    FVector ShotDirection(FVector TargetPoint) const;
    // 释放与取消共用同一可靠通道，重复或过期编号不再生效。
    UFUNCTION(Server, Reliable)
    void ServerEndBow(const FGHActionEpoch& Epoch, int32 Request, bool bShoot, FVector_NetQuantize10 TargetPoint);
    UFUNCTION(Server, Reliable)
    void ServerMakeArrows(const FGHActionEpoch& Epoch, int32 ExpectedRevision);

private:
    virtual void InitializeComponent() override;
    void Equipped(const UGHInventoryComponent& Bag);
    void StopUse();
    UPROPERTY(Replicated) FGHRangedRecovery ControlRecovery;
    bool CanPredictShot() const;
    double RemainingCooldown(double Predicted, double Until) const;
    AGHPlanetCharacter& Character() const;
    UFUNCTION(Client, Reliable)
    void ClientRefill(const FGHActionEpoch& Epoch, const FText& Message);

    friend class FGHArcheryTest;
    friend class FGHDebugCombatTest;
    friend struct GH::FirearmTest::FRun;
    FText Notice;
    double NoticeUntil = 0.;
    UFUNCTION(Server, Reliable)
    void ServerBeginBow(const FGHActionEpoch& Epoch, int32 Request, int32 Seat, FVector_NetQuantizeNormal Direction);
    UFUNCTION(Server, Unreliable)
    void ServerAimBow(const FGHActionEpoch& Epoch, int32 Request, uint16 Sample, FVector_NetQuantizeNormal Direction);
    UFUNCTION(Client, Reliable)
    void ClientRejectBow(const FGHActionEpoch& Epoch, int32 Request, EGHBowBlock Block);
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
    FGHActionEpoch DrawEpoch;
    int32 LastRequest = 0, DrawSeat = 0;
    uint16 AimSample = 0;
    double NextAim = 0, NextShot = 0, ReleasedAt = -1.;
    FVector SentDirection = FVector::ZeroVector;
    TOptional<FVector> SightPoint;
    float SightWeight = 0.f;
    FTimerHandle DrawWatch;
    TOptional<FVector> PendingBowTarget;
    void FinishBowShot(FGHActionEpoch Epoch, int32 Request);
    void CheckDraw();
    EGHBowBlock DrawBlock(FVector Direction) const;
    void StartDraw(int32 Request, FVector Direction);
    bool Shoot(FVector Direction);

    UGHInventoryComponent* Inventory() const;
    const GH::Pack::FRangedProfile* RangedProfile() const;
    FVector ShotOrigin(const GH::Pack::FRangedProfile* Profile) const;
    bool AllowsShot(FVector Direction, const GH::Pack::FRangedProfile* Profile) const;

    UPROPERTY(ReplicatedUsing=OnRep_Firearm)
    FGHFirearmPose Firearm;
    UFUNCTION()
    void OnRep_Firearm(const FGHFirearmPose& Previous);
    double LocalStart = -1.;
    FTimerHandle ReloadTimer;
    double NextFire = 0., NextSight = 0.;
    uint32 GunRequest = 0;
    bool bPredictingGun = false;
    int32 GunShots = 0;
    float GunDuration() const { return Firearm.Duration; }
    gametools::combat::Magazine ReadMagazine(const GH::Pack::FRangedProfile* Gun, const FGHAmmunition& Ammo) const;
    UGHInventoryComponent* ValidateFirearm(uint8 Entry) const;
    void StartFirearm(const GH::Pack::FRangedProfile& Gun, FVector TargetPoint, bool bReload);
    void QueueAutoReload(const gametools::combat::Magazine& Magazine);
    void AutoReload(FGHActionEpoch Epoch, uint8 Entry);
    void StartReload(const FGHActionEpoch& Epoch, const GH::Pack::FRangedProfile& Gun, uint8 Entry);
    void FinishReload(FGHActionEpoch Epoch, uint8 Entry);
    UFUNCTION(Client, Reliable)
    void ClientAutoReload(const FGHActionEpoch& Epoch, uint8 Entry, float Started, float Duration);
    UFUNCTION(Server, Reliable)
    void ServerFirearm(const FGHActionEpoch& Epoch, uint8 Entry, uint32 Request, bool bReload, FVector_NetQuantize10 TargetPoint);
    UFUNCTION(NetMulticast, Unreliable)
    void MulticastSurfaceHit(AActor* Moving, FVector_NetQuantize10 Point, FVector_NetQuantizeNormal Normal);
    UFUNCTION(Client, Reliable)
    void ClientRejectFirearm(const FGHActionEpoch& Epoch, uint32 Request);
    UFUNCTION(Server, Unreliable)
    void ServerGunSight(const FGHActionEpoch& Epoch, uint8 Entry, FVector_NetQuantizeNormal Direction);
};
