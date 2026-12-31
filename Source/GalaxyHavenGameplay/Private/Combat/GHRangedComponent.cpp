#include "Combat/GHRangedComponent.h"
#include "Planet/GHPlanetCatalog.h"
#include "Combat/GHArrow.h"
#include "Combat/GHRangedWeapons.h"
#include "Debug/GHDebug.h"
#include "Engine/World.h"
#include "GameFramework/GameStateBase.h"
#include "Inventory/GHInventoryComponent.h"
#include "Net/UnrealNetwork.h"
#include "Planet/GHPlanetCharacter.h"
#include "TimerManager.h"
#include <gametools/combat/magazine.hpp>

UGHRangedComponent::UGHRangedComponent()
{
    SetIsReplicatedByDefault(true);
    bWantsInitializeComponent = true;
}

void UGHRangedComponent::InitializeComponent()
{
    Super::InitializeComponent();
    auto& Hands = Character().Hands();
    Hands.Equipped.BindUObject(this, &UGHRangedComponent::Equipped);
    Hands.UseStopped.BindUObject(this, &UGHRangedComponent::StopUse);
}

void UGHRangedComponent::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME(UGHRangedComponent, Shots);
    DOREPLIFETIME_CONDITION(UGHRangedComponent, ControlRecovery, COND_OwnerOnly);
    DOREPLIFETIME_CONDITION(UGHRangedComponent, Bow, COND_SimulatedOnly);
    DOREPLIFETIME_CONDITION(UGHRangedComponent, Firearm, COND_SimulatedOnly);
}

AGHPlanetCharacter& UGHRangedComponent::Character() const
{
    return *CastChecked<AGHPlanetCharacter>(GetOwner());
}

UGHInventoryComponent* UGHRangedComponent::Inventory() const
{
    return UGHInventoryComponent::ForPlayer(Character());
}

const GH::Pack::FRangedProfile* UGHRangedComponent::RangedProfile() const
{
    return GH::Pack::FindRanged(GH::Pack::EEntry(Character().Hands().HeldEntry()));
}

FVector UGHRangedComponent::ShotOrigin() const
{
    return ShotOrigin(DrawingBow() ? nullptr : RangedProfile());
}

FVector UGHRangedComponent::ShotOrigin(const GH::Pack::FRangedProfile* Profile) const
{
    const double Height = DrawingBow() ? BowRules.Height : Profile ? Profile->HeightCm.Get(GetWorld()) : 0.;
    return GetOwner()->GetActorLocation()+GetOwner()->GetActorUpVector()*Height;
}

FVector UGHRangedComponent::ShotDirection(FVector TargetPoint) const
{
    if (TargetPoint.ContainsNaN()) return FVector::ZeroVector;
    return (TargetPoint - ShotOrigin()).GetSafeNormal();
}

TOptional<FVector> UGHRangedComponent::ResolveSightPoint(FVector Eye, FVector Aim, AActor** OutHit) const
{
    if (OutHit) *OutHit = nullptr;
    const auto& Pawn = Character();
    const auto* Profile = RangedProfile();
    if (!Profile || Eye.ContainsNaN() || Aim.ContainsNaN() || !Aim.IsNormalized()) return {};
    const FVector Origin = ShotOrigin(Profile);
    const double Range = DrawingBow() ? BowRules.Range : Profile->RangeCm.Get(GetWorld());
    const double Radius = DrawingBow() ? BowRules.Radius : Profile->RadiusCm.Get(GetWorld());
    // 镜头可能在玩家背后数米，从与发射点齐平的准星射线开始，排除身后目标。
    const FVector Start = Eye + Aim*FMath::Max(0.,(Origin-Eye).Dot(Aim));
    double Distance;
    // 保留准星射线上的入点，瞄到边缘也不吸附到目标中心。再从发射点复查近身遮挡。
    GH::Archery::Trace(Pawn,Start,Aim,Range,Radius,Distance);
    const FVector Point = Start + Aim*Distance;
    const FVector Direction = (Point-Origin).GetSafeNormal();
    if (!Direction.IsNormalized()) return {};
    if (GH::Planet::CrossesProtected(*GetWorld(), Origin, Origin + Direction * Range, Radius)) return {};
    if (OutHit) *OutHit = GH::Archery::Trace(Pawn,Origin,Direction,Range,Radius,Distance);
    return Point;
}

bool UGHRangedComponent::AllowsShot(FVector Direction, const GH::Pack::FRangedProfile* Profile) const
{
    if (Direction.ContainsNaN() || !Direction.IsNormalized()) return false;
    const auto& Pawn = Character();
    // 步行中可以侧移、倒退，按同步的视角朝向复核，不能直接向镜头后方发射。
    const FVector Up = Pawn.GetActorUpVector();
    FVector Front = FVector::VectorPlaneProject(Pawn.GetControlRotation().Vector(),Up).GetSafeNormal();
    if (Front.IsNearlyZero()) Front = FVector::VectorPlaneProject(Pawn.GetActorForwardVector(),Up).GetSafeNormal();
    return Profile && !Front.IsNearlyZero() && Direction.Dot(Front) >=
        -FMath::Sin(FMath::DegreesToRadians(Profile->BackToleranceDeg.Get(GetWorld())));
}

void UGHRangedComponent::ResetControl(bool bSameOwner)
{
    // 更换操作者时丢弃旧请求和旁观姿态，不向新持有者发送取消。原持有者重绑不能缩短射击间隔。
    auto& Timers = GetWorld()->GetTimerManager();
    Timers.ClearTimer(DrawWatch);
    Timers.ClearTimer(ReloadTimer);
    PendingBowTarget.Reset();
    LastRequest = 0;
    GunRequest = 0;
    DrawEpoch = {};
    bPredictingGun = false;
    const bool bHasArrow = bSameOwner && Bow.bHasArrow;
    Bow = {};
    Bow.bHasArrow = bHasArrow;
    Firearm = {};
    PreviewBow({}, 0.f);
    ReleasedAt = LocalStart = -1.;
    NextSight = NoticeUntil = 0.;
    const bool bAuthority = GetOwner()->HasAuthority();
    if (!bSameOwner || !bAuthority) NextShot = NextFire = 0.;
    if (!bAuthority) return;
    const double Now = GetWorld()->GetTimeSeconds();
    ControlRecovery = {FGHActionEpoch(Character()), NextShot > Now ? NextShot : 0., NextFire > Now ? NextFire : 0.};
    Bow.ReadyAt = NextShot;
}

bool UGHRangedComponent::CanPredictShot() const
{
    // 角色和组件复制顺序不固定。两边都到达本次接管后才可预测。
    const auto& Pawn = Character();
    return Pawn.CanSendInput() && ControlRecovery.Epoch == FGHActionEpoch(Pawn) && GetWorld()->GetGameState();
}

double UGHRangedComponent::RemainingCooldown(double Predicted, double Until) const
{
    // 弓按实际输入计时，枪按世界时间计时。只比较剩余秒数，不能直接比较不同时钟的时间戳。
    if (Until > 0. && CanPredictShot())
        Predicted = FMath::Max(Predicted, Until - GetWorld()->GetGameState()->GetServerWorldTimeSeconds());
    return FMath::Max(0., Predicted);
}

void UGHRangedComponent::LoseControl()
{
    // 同帧到达的模拟姿态由 OnRep 接管，只清除仍在本地预测的武器。
    PreviewBow({}, 0.f);
    NoticeUntil = 0.;
    if (DrawEpoch.Control)
    {
        Bow = {};
        ReleasedAt = -1.;
    }
    if (bPredictingGun)
    {
        Firearm = {};
        LocalStart = -1.;
    }
}

void UGHRangedComponent::Reload()
{
    const auto Item = Character().HeldItem();
    if (Item == EGHHeldItem::Firearm) return UseFirearm(FVector::ZeroVector, true);
    if (Item != EGHHeldItem::Bow || !Character().CanSendInput()) return;
    if (DrawingBow()) return NotifyBow(INVTEXT("拉弓时无法制箭"));
    if (const auto* Bag = Inventory()) ServerMakeArrows(FGHActionEpoch(Character()), Bag->GetSnapshot().Revision);
}

void UGHRangedComponent::Equipped(const UGHInventoryComponent& Bag)
{
    if (Character().HeldItem() == EGHHeldItem::Firearm)
        QueueAutoReload(ReadMagazine(RangedProfile(), Bag.Ammunition()));
}

void UGHRangedComponent::StopUse()
{
    if (!GH::Planet::IsRanged(Character().HeldItem())) return;
    CancelBow();
    PreviewBow({},0.f);
    ReleasedAt = -1.;
    LocalStart = -1.;
    // 旁观者只停止本地播放。保留服务器的完整姿态，后续增量可能只更新了起始时间。
    if (GetOwner()->GetLocalRole() == ROLE_SimulatedProxy) return;
    Firearm = {};
    if (GetOwner()->HasAuthority()) GetWorld()->GetTimerManager().ClearTimer(ReloadTimer);
}

bool UGHRangedComponent::GetUse(float& Phase, FVector& Target) const
{
    if (Character().HeldItem() == EGHHeldItem::Bow)
    {
        if (ReleasedAt < 0. || DrawingBow()) return false;
        Phase = float((FPlatformTime::Seconds() - ReleasedAt) * 1000. / GH::Debug::Read(GetWorld(), EGHParam::BowRecoveryMs));
        Target = ShotOrigin() + Bow.Direction * 100.;
        return Phase >= 0.f && Phase < 1.f;
    }
    if (LocalStart < 0. || Firearm.Entry != Character().Hands().HeldEntry()) return false;
    const double Elapsed = GetWorld()->GetTimeSeconds() - LocalStart;
    if (Elapsed < 0. || Elapsed >= Firearm.Duration) return false;
    Phase = float(Elapsed / Firearm.Duration);
    Target = Firearm.Target;
    return true;
}
