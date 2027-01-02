#include "Combat/GHRangedComponent.h"
#include "Planet/GHPlanetCatalog.h"
#include "Combat/GHArrow.h"
#include "Combat/GHCombatTarget.h"
#include "Combat/GHRangedWeapons.h"
#include "Components/SceneComponent.h"
#include "Engine/World.h"
#include "GameFramework/GameStateBase.h"
#include "Inventory/GHInventoryComponent.h"
#include "Planet/GHPlanetCharacter.h"
#include "TimerManager.h"
#include <gametools/combat/magazine.hpp>

UGHRangedComponent::FOnSurfaceHit UGHRangedComponent::SurfaceHit;

using gametools::combat::MagazineAction;

gametools::combat::Magazine UGHRangedComponent::ReadMagazine(
    const GH::Pack::FRangedProfile* Gun, const FGHAmmunition& Ammo) const
{
    if (!Gun || !Ammo.Spent.IsValidIndex(Gun->MagazineIndex)) return {};
    return {int32(Gun->Capacity.Get(GetWorld())), Ammo.Spent[Gun->MagazineIndex], Ammo.Reserve};
}

FGHMagazineView UGHRangedComponent::MagazineView() const
{
    const auto* Bag = Inventory();
    if (!Bag) return {};
    const auto Ammo = ReadMagazine(RangedProfile(),Bag->Ammunition());
    return {Ammo.rounds(), Ammo.capacity, Ammo.can_reload(), Ammo.reserve > 0};
}

bool UGHRangedComponent::Reloading() const
{
    return Firearm.bReload && Firearm.Entry == Character().Hands().HeldEntry() && LocalStart >= 0. &&
        GetWorld()->GetTimeSeconds() - LocalStart < GunDuration();
}

void UGHRangedComponent::UseFirearm(FVector TargetPoint, bool bReload)
{
    const auto& Pawn = Character();
    const uint8 Entry = Pawn.Hands().HeldEntry();
    if (!CanPredictShot() || Pawn.HeldItem()!=EGHHeldItem::Firearm || GunRequest==uint32(MAX_int32) ||
        RemainingCooldown(NextFire - GetWorld()->GetTimeSeconds(), ControlRecovery.GunUntil) > 0. ||
        Reloading() || Pawn.Hands().IsCarrying() || !Pawn.Actions().Allows(EGHMotion::Tool)) return;
    // 翻滚等动作可能取消自动装填，空匣再次按开火也能接回换弹。
    const auto* Gun = RangedProfile();
    const auto* Bag = Inventory();
    if (!Gun || !Bag) return;
    const auto Action = ReadMagazine(Gun,Bag->Ammunition()).use(bReload);
    if (Action == MagazineAction::Blocked || (Action == MagazineAction::Fire && !ShotDirection(TargetPoint).IsNormalized())) return;
    bReload = Action == MagazineAction::Reload;
    if (bReload) TargetPoint = FVector::ZeroVector;
    // 本机只预测动作，弹匣和伤害等待服务端回执。
    bPredictingGun = true;
    StartFirearm(*Gun,TargetPoint,bReload);
    ServerFirearm(FGHActionEpoch(Pawn), Entry,++GunRequest,bReload,TargetPoint);
}

void UGHRangedComponent::StartFirearm(const GH::Pack::FRangedProfile& Gun, FVector TargetPoint, bool bReload)
{
    auto& Hands = Character().Hands();
    Firearm.Entry = Hands.HeldEntry();
    LocalStart = GetWorld()->GetTimeSeconds();
    Firearm.Started = float(LocalStart);
    Firearm.bReload = bReload;
    Firearm.Duration = float((bReload ? Gun.ReloadMs : Gun.IntervalMs).Get(GetWorld()) * .001);
    Firearm.Target = TargetPoint;
    Hands.InterruptGesture();
    if (!bReload) NextFire = LocalStart + GunDuration();
    if (GetOwner()->HasAuthority()) GetOwner()->ForceNetUpdate();
}

UGHInventoryComponent* UGHRangedComponent::ValidateFirearm(uint8 Entry) const
{
    const auto& Pawn = Character();
    auto* Bag = Inventory();
    if (Pawn.HeldItem()!=EGHHeldItem::Firearm || Pawn.Hands().HeldEntry()!=Entry || !Pawn.IsPlayerControlled() ||
        !Bag || !Bag->GetSnapshot().Layout.Has(GH::Pack::EEntry(Entry)) ||
        Pawn.Hands().IsCarrying() || !Pawn.Actions().Allows(EGHMotion::Tool)) return nullptr;
    return Bag;
}

void UGHRangedComponent::ServerFirearm_Implementation(const FGHActionEpoch& Epoch, uint8 Entry, uint32 Request,
    bool bReload, FVector_NetQuantize10 TargetPoint)
{
    // 开火与装填共用可靠通道。拒绝过的请求也不能等冷却结束后再次执行。
    auto& Pawn = Character();
    if (GetNetMode() != NM_DedicatedServer)
    {
        if (Epoch.Matches(Pawn) && Request>GunRequest && Request<=uint32(MAX_int32))
        {
            GunRequest = Request;
            ClientRejectFirearm(Epoch, Request);
        }
        return;
    }
    if (!Epoch.Matches(Pawn) || Request<=GunRequest || Request>uint32(MAX_int32)) return;
    GunRequest = Request;
    // 自动换弹回执到达前的重复按键不能打断已开始的换弹动作。
    if (Firearm.bReload && Entry == Pawn.Hands().HeldEntry())
    {
        ClientAutoReload(Epoch, Entry,Firearm.Started,Firearm.Duration);
        return;
    }
    auto* Bag = ValidateFirearm(Entry);
    if (!Bag || GetWorld()->GetTimeSeconds()<NextFire) return ClientRejectFirearm(Epoch, Request);
    const auto* Gun = RangedProfile();
    if (!Gun) return ClientRejectFirearm(Epoch, Request);
    auto Magazine = ReadMagazine(Gun,Bag->Ammunition());
    // 客户端已将空匣按键转成装填。服务端只执行与请求一致的动作。
    const auto Requested = bReload ? MagazineAction::Reload : MagazineAction::Fire;
    if (Magazine.use(bReload) != Requested) return ClientRejectFirearm(Epoch, Request);
    if (bReload) return StartReload(Epoch, *Gun,Entry);
    // 客户端只指定瞄准点。射向、有效射程和沿途首个命中由专服从当前枪口复核。
    const FVector Ray = ShotDirection(TargetPoint);
    if (!AllowsShot(Ray,Gun) || GH::Planet::Protected(*GetWorld(), Pawn.GetActorLocation()))
        return ClientRejectFirearm(Epoch, Request);
    const FVector Origin = ShotOrigin(Gun);
    const double Range = Gun->RangeCm.Get(GetWorld());
    const double Radius = Gun->RadiusCm.Get(GetWorld());
    const FGHArrowSource Source(Pawn);
    // EnsureShot 装载碰撞会触发回调。先复核代次，再扣弹；扣弹后若本次射击已失效，退回这一发。
    const int32 PreviousSpent = Magazine.spent - 1;
    if (!GH::Archery::EnsureShot(*GetWorld(), Origin, Ray, Range, Radius) || !Source.Get() ||
        Inventory() != Bag || !Epoch.Matches(Pawn))
        return ClientRejectFirearm(Epoch, Request);
    if (!Bag->CommitMagazine(Gun->MagazineIndex,Magazine.spent))
        return ClientRejectFirearm(Epoch, Request);
    if (!Epoch.Matches(Pawn) || !Source.Get())
    {
        Bag->CommitMagazine(Gun->MagazineIndex, PreviousSpent);
        return ClientRejectFirearm(Epoch, Request);
    }
    StartFirearm(*Gun,TargetPoint,false);
    const int32 ShotId = ++GunShots;
    QueueAutoReload(Magazine);
    const int32 Power = int32(Gun->Damage.Get(GetWorld()));
    double Distance = 0.;
    FHitResult Surface;
    const FGHTargetScope Scope(Pawn);
    auto* Actor = GH::Archery::TraceShot(Source, Scope, Origin, Ray,
        Range, Radius, Distance, Surface);
    if (!IsValid(this) || !Source.Get()) return;
    if (auto* Target = GH::Combat::Eligible(Actor,Pawn,&Scope))
        Target->RangedHit(Pawn,Origin + Ray*Distance,Power,
            ShotId,EGHImpactSource::Firearm,Ray,Gun->bHeavyHit);
    else if (Surface.IsValidBlockingHit() && !Cast<APawn>(Surface.GetActor()))
    {
        // 地形与静态建筑两端各自生成。运动刚体使用局部坐标，避免到包时弹孔留在空中。
        auto* Body = Surface.GetActor();
        if (Body && Body->GetIsReplicated() && Body->GetRootComponent() &&
            Body->GetRootComponent()->GetMobility() == EComponentMobility::Movable)
        {
            const auto& Pose = Body->GetActorTransform();
            MulticastSurfaceHit(Body,Pose.InverseTransformPosition(Surface.ImpactPoint),
                Pose.InverseTransformVectorNoScale(Surface.ImpactNormal));
        }
        else MulticastSurfaceHit(nullptr,Surface.ImpactPoint,Surface.ImpactNormal);
    }
}

void UGHRangedComponent::MulticastSurfaceHit_Implementation(AActor* Moving, FVector_NetQuantize10 Point,
    FVector_NetQuantizeNormal Normal)
{
    if (GetNetMode()!=NM_Client) return;
    const FTransform Pose = Moving ? Moving->GetActorTransform() : FTransform::Identity;
    SurfaceHit.Broadcast(Character(),Pose.TransformPosition(Point),
        Pose.TransformVectorNoScale(Normal).GetSafeNormal());
}

void UGHRangedComponent::QueueAutoReload(const gametools::combat::Magazine& Magazine)
{
    // 最后一枪先播完后坐和回正。切枪时 StopUse 清除这个计时器，再次装备空枪会重新排队。
    if (!Magazine.auto_reload()) return;
    const auto& Pawn = Character();
    const auto Callback = FTimerDelegate::CreateUObject(this, &UGHRangedComponent::AutoReload,
        FGHActionEpoch(Pawn), Pawn.Hands().HeldEntry());
    const float Delay = FMath::Max(.01f,float(NextFire - GetWorld()->GetTimeSeconds()));
    GetWorld()->GetTimerManager().SetTimer(ReloadTimer,Callback,Delay,false);
}

void UGHRangedComponent::AutoReload(FGHActionEpoch Epoch, uint8 Entry)
{
    if (!Epoch.Matches(Character()) || Firearm.bReload) return;
    const auto* Bag = ValidateFirearm(Entry);
    const auto* Gun = RangedProfile();
    if (!Bag || !Gun || !ReadMagazine(Gun,Bag->Ammunition()).auto_reload()) return;
    StartReload(Epoch, *Gun,Entry);
    // 持枪者平时预测动作，装备状态只复制给旁观者，自动换弹需单独通知持枪者。
    ClientAutoReload(Epoch, Entry,Firearm.Started,Firearm.Duration);
}

void UGHRangedComponent::StartReload(const FGHActionEpoch& Epoch, const GH::Pack::FRangedProfile& Gun, uint8 Entry)
{
    StartFirearm(Gun,FVector::ZeroVector,true);
    const auto Callback = FTimerDelegate::CreateUObject(this,&UGHRangedComponent::FinishReload, Epoch, Entry);
    GetWorld()->GetTimerManager().SetTimer(ReloadTimer,Callback,GunDuration(),false);
}

void UGHRangedComponent::ClientAutoReload_Implementation(const FGHActionEpoch& Epoch, uint8 Entry, float Started, float Duration)
{
    const auto& Pawn = Character();
    if (!Epoch.Matches(Pawn) || Pawn.Hands().HeldEntry()!=Entry || Pawn.Health()<=0) return;
    const FGHFirearmPose Previous = Firearm;
    Firearm.Entry = Entry;
    Firearm.bReload = true;
    Firearm.Started = Started;
    Firearm.Duration = Duration;
    Pawn.Hands().InterruptGesture();
    OnRep_Firearm(Previous);
}

void UGHRangedComponent::FinishReload(FGHActionEpoch Epoch, uint8 Entry)
{
    if (!Epoch.Matches(Character()) || !Firearm.bReload || Character().Hands().HeldEntry()!=Entry) return;
    // 动作结束才扣备弹。按缺口装填，剩余不足一匣时只装实际取到的数量。
    const auto* Gun = RangedProfile();
    if (auto* Bag = ValidateFirearm(Entry); Bag && Gun)
    {
        const auto Before = Bag->Ammunition();
        const int32 PreviousSpent = Before.Spent.IsValidIndex(Gun->MagazineIndex) ? Before.Spent[Gun->MagazineIndex] : 0;
        const int32 PreviousReserve = Before.Reserve;
        auto Magazine = ReadMagazine(Gun,Before);
        const int32 Loaded = Magazine.finish_reload();
        if (!Bag->CommitMagazine(Gun->MagazineIndex,Magazine.spent,Loaded))
        {
            Firearm.bReload = false;
            Firearm.Started = -1.f;
            LocalStart = -1.;
            GetOwner()->ForceNetUpdate();
            return ClientRejectFirearm(Epoch, GunRequest);
        }
        if (!Epoch.Matches(Character()))
        {
            Bag->RestoreMagazine(Gun->MagazineIndex, PreviousSpent, PreviousReserve);
            Firearm.bReload = false;
            Firearm.Started = -1.f;
            LocalStart = -1.;
            GetOwner()->ForceNetUpdate();
            return ClientRejectFirearm(Epoch, GunRequest);
        }
    }
    Firearm.bReload = false;
    Firearm.Started = -1.f;
    LocalStart = -1.;
    GetOwner()->ForceNetUpdate();
}

void UGHRangedComponent::ClientRejectFirearm_Implementation(const FGHActionEpoch& Epoch, uint32 Request)
{
    if (Epoch.Matches(Character()) && Character().HeldItem()==EGHHeldItem::Firearm && Request==GunRequest)
    {
        Firearm.bReload = false;
        LocalStart = -1.;
        NextFire = 0.;
    }
}

void UGHRangedComponent::AimFirearm(FVector Direction)
{
    const auto& Pawn = Character();
    if (!Pawn.CanSendInput() || Pawn.HeldItem()!=EGHHeldItem::Firearm) return;
    const double Now = GetWorld()->GetTimeSeconds();
    const bool ChangedAim = Firearm.Sight.IsNearlyZero()!=Direction.IsNearlyZero();
    const bool Same = Firearm.Sight.Equals(Direction,.01);
    bPredictingGun = true;
    Firearm.Entry = Pawn.Hands().HeldEntry();
    Firearm.Sight = Direction;
    if (!ChangedAim && (Now < NextSight || (Same && Now < NextSight+.25))) return;
    NextSight = Now + .075;
    ServerGunSight(FGHActionEpoch(Pawn), Firearm.Entry, Direction);
}

void UGHRangedComponent::ServerGunSight_Implementation(const FGHActionEpoch& Epoch, uint8 Entry, FVector_NetQuantizeNormal Direction)
{
    const auto& Pawn = Character();
    if (GetNetMode() != NM_DedicatedServer || !Epoch.Matches(Pawn) || Pawn.HeldItem() != EGHHeldItem::Firearm || Pawn.Hands().HeldEntry() != Entry) return;
    if (!Direction.IsNearlyZero() && !AllowsShot(Direction, RangedProfile())) return;
    Firearm.Entry = Entry;
    Firearm.Sight = Direction;
}

FVector UGHRangedComponent::GunSight() const
{
    return Firearm.Entry == Character().Hands().HeldEntry() ? FVector(Firearm.Sight) : FVector::ZeroVector;
}

void UGHRangedComponent::OnRep_Firearm(const FGHFirearmPose& Previous)
{
    bPredictingGun = GetOwner()->GetLocalRole() == ROLE_AutonomousProxy;
    // 瞄准方向可频繁变化，只有开始新动作时才用服务器时钟校正一次相位。
    if (Firearm.Started == Previous.Started && Firearm.Entry == Previous.Entry) return;
    const auto* Game = GetWorld()->GetGameState();
    const double Age = Game ? FMath::Max(0., Game->GetServerWorldTimeSeconds() - double(Firearm.Started)) : 0.;
    LocalStart = Firearm.Started < 0.f ? -1. : GetWorld()->GetTimeSeconds() - Age;
}
