#include "Combat/GHRangedComponent.h"
#include "Combat/GHArrow.h"
#include "Combat/GHBeast.h"
#include "Combat/GHRangedWeapons.h"
#include "Components/SceneComponent.h"
#include "Debug/GHDebug.h"
#include "Engine/World.h"
#include "GameFramework/GameStateBase.h"
#include "Inventory/GHInventoryComponent.h"
#include "Planet/GHPlanetCharacter.h"
#include "TimerManager.h"
#include <gametools/combat/magazine.hpp>

UGHRangedComponent::FOnSurfaceHit UGHRangedComponent::SurfaceHit;

namespace
{
    constexpr int32 GunCount = int32(GH::Pack::EEntry::LongPistol) - int32(GH::Pack::EEntry::Rifle) + 1;

    int32 GunIndex(uint8 Entry)
    {
        const int32 Index = int32(Entry) - int32(GH::Pack::EEntry::Rifle);
        return Index >= 0 && Index < GunCount ? Index : INDEX_NONE;
    }

    using gametools::combat::MagazineAction;
}

gametools::combat::Magazine UGHRangedComponent::ReadMagazine(
    const GH::Pack::FRangedProfile* Gun, const FGHAmmunition& Ammo) const
{
    static_assert(UE_ARRAY_COUNT(Ammo.Spent) == GunCount);
    const int32 Index = GunIndex(Character().Hands().HeldEntry());
    if (Index == INDEX_NONE || !Gun) return {};
    return {int32(GH::Debug::Read(GetWorld(), Gun->Capacity)), Ammo.Spent[Index], Ammo.Reserve};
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
    if (GetNetMode()!=NM_Client || !Pawn.IsLocallyControlled() || GunIndex(Entry)==INDEX_NONE ||
        GunRequest==uint32(MAX_int32) || GetWorld()->GetTimeSeconds()<NextFire ||
        Reloading() || Pawn.Hands().IsCarrying() || !Pawn.Actions().Allows(EGHMotion::Tool)) return;
    // 翻滚等动作可能取消自动装填，空匣再次按开火也能接回换弹。
    const auto* Gun = RangedProfile();
    const auto* Bag = Inventory();
    if (!Bag) return;
    const auto Action = ReadMagazine(Gun,Bag->Ammunition()).use(bReload);
    if (Action == MagazineAction::Blocked || (Action == MagazineAction::Fire && !ShotDirection(TargetPoint).IsNormalized())) return;
    bReload = Action == MagazineAction::Reload;
    if (bReload) TargetPoint = FVector::ZeroVector;
    // 本机只预测动作，弹匣和伤害等待服务端回执。
    StartFirearm(*Gun,TargetPoint,bReload);
    ServerFirearm(Entry,Pawn.Actions().Life(),++GunRequest,bReload,TargetPoint);
}

void UGHRangedComponent::StartFirearm(const GH::Pack::FRangedProfile& Gun, FVector TargetPoint, bool bReload)
{
    auto& Hands = Character().Hands();
    Firearm.Entry = Hands.HeldEntry();
    LocalStart = GetWorld()->GetTimeSeconds();
    Firearm.Started = float(LocalStart);
    Firearm.bReload = bReload;
    Firearm.Duration = float(GH::Debug::Read(GetWorld(), bReload ? Gun.ReloadMs : Gun.IntervalMs) * .001);
    Firearm.Target = TargetPoint;
    Hands.InterruptGesture();
    if (!bReload) NextFire = LocalStart + GunDuration();
    if (GetOwner()->HasAuthority()) GetOwner()->ForceNetUpdate();
}

UGHInventoryComponent* UGHRangedComponent::ValidateFirearm(uint8 Entry, int32 Life) const
{
    const auto& Pawn = Character();
    auto* Bag = Inventory();
    if (GunIndex(Entry)==INDEX_NONE || Pawn.Hands().HeldEntry()!=Entry || !Pawn.IsPlayerControlled() ||
        !Bag || !Bag->GetSnapshot().Layout.Has(GH::Pack::EEntry(Entry)) || Life!=Pawn.Actions().Life() ||
        !IsValid(&Pawn.Mount()) || Pawn.Hands().IsCarrying() || !Pawn.Actions().Allows(EGHMotion::Tool)) return nullptr;
    return Bag;
}

void UGHRangedComponent::ServerFirearm_Implementation(uint8 Entry, int32 Life, uint32 Request,
    bool bReload, FVector_NetQuantize10 TargetPoint)
{
    // 开火与装填共用可靠通道。拒绝过的请求也不能等冷却结束后再次执行。
    if (Request<=GunRequest || Request>uint32(MAX_int32)) return;
    GunRequest = Request;
    auto& Pawn = Character();
    // 自动换弹回执到达前的重复按键不能打断已开始的换弹动作。
    if (Firearm.bReload && Entry == Pawn.Hands().HeldEntry() && Life == Pawn.Actions().Life())
    {
        ClientAutoReload(Entry,Life,Firearm.Started,Firearm.Duration);
        return;
    }
    auto* Bag = ValidateFirearm(Entry,Life);
    if (!Bag || GetWorld()->GetTimeSeconds()<NextFire) return ClientRejectFirearm(Request);
    const auto* Gun = RangedProfile();
    auto Magazine = ReadMagazine(Gun,Bag->Ammunition());
    // 客户端已将空匣按键转成装填。服务端只执行与请求一致的动作。
    const auto Requested = bReload ? MagazineAction::Reload : MagazineAction::Fire;
    if (Magazine.use(bReload) != Requested) return ClientRejectFirearm(Request);
    if (bReload) return StartReload(*Gun,Entry,Life);
    // 客户端只指定瞄准点。射向、有效射程和沿途首个命中由专服从当前枪口复核。
    const FVector Ray = ShotDirection(TargetPoint);
    if (!AllowsShot(Ray,Gun)) return ClientRejectFirearm(Request);
    const FVector Origin = ShotOrigin(Gun);
    const double Range = GH::Debug::Read(GetWorld(), Gun->RangeCm);
    const double Radius = GH::Debug::Read(GetWorld(), Gun->RadiusCm);
    if (!GH::Archery::EnsureShot(*GetWorld(), Origin, Ray, Range, Radius) ||
        !Bag->CommitMagazine(GunIndex(Entry),Magazine.spent))
        return ClientRejectFirearm(Request);
    StartFirearm(*Gun,TargetPoint,false);
    const int32 ShotId = ++GunShots;
    QueueAutoReload(Magazine);
    const FGHArrowSource Source(Pawn);
    const int32 Power = int32(GH::Debug::Read(GetWorld(),Gun->Damage));
    double Distance = 0.;
    FHitResult Surface;
    auto* Beast = GH::Archery::TraceShot(Source, FGHTrainingEncounter(Pawn), Origin, Ray,
        Range, Radius, Distance, Surface);
    if (!IsValid(this) || !Source.Get()) return;
    if (Beast) Beast->RangedHit(Pawn,Origin + Ray*Distance,Power,
        ShotId,EGHImpactSource::Firearm,Ray,GH::Pack::EEntry(Entry)==GH::Pack::EEntry::LongPistol);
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
        Pawn.Hands().HeldEntry(), Pawn.Actions().Life());
    const float Delay = FMath::Max(.01f,float(NextFire - GetWorld()->GetTimeSeconds()));
    GetWorld()->GetTimerManager().SetTimer(ReloadTimer,Callback,Delay,false);
}

void UGHRangedComponent::AutoReload(uint8 Entry, int32 Life)
{
    if (Firearm.bReload) return;
    const auto* Bag = ValidateFirearm(Entry,Life);
    const auto* Gun = RangedProfile();
    if (!Bag || !ReadMagazine(Gun,Bag->Ammunition()).auto_reload()) return;
    StartReload(*Gun,Entry,Life);
    // 持枪者平时预测动作，装备状态只复制给旁观者，自动换弹需单独通知持枪者。
    ClientAutoReload(Entry,Life,Firearm.Started,Firearm.Duration);
}

void UGHRangedComponent::StartReload(const GH::Pack::FRangedProfile& Gun, uint8 Entry, int32 Life)
{
    StartFirearm(Gun,FVector::ZeroVector,true);
    const auto Callback = FTimerDelegate::CreateUObject(this,&UGHRangedComponent::FinishReload,Entry,Life);
    GetWorld()->GetTimerManager().SetTimer(ReloadTimer,Callback,GunDuration(),false);
}

void UGHRangedComponent::ClientAutoReload_Implementation(uint8 Entry, int32 Life, float Started, float Duration)
{
    const auto& Pawn = Character();
    if (Pawn.Hands().HeldEntry()!=Entry || Pawn.Actions().Life()!=Life || Pawn.Health()<=0) return;
    const FGHFirearmPose Previous = Firearm;
    Firearm.Entry = Entry;
    Firearm.bReload = true;
    Firearm.Started = Started;
    Firearm.Duration = Duration;
    Pawn.Hands().InterruptGesture();
    OnRep_Firearm(Previous);
}

void UGHRangedComponent::FinishReload(uint8 Entry, int32 Life)
{
    if (!Firearm.bReload || Character().Hands().HeldEntry()!=Entry) return;
    // 动作结束才扣备弹。按缺口装填，剩余不足一匣时只装实际取到的数量。
    if (auto* Bag = ValidateFirearm(Entry,Life))
    {
        auto Magazine = ReadMagazine(RangedProfile(),Bag->Ammunition());
        const int32 Loaded = Magazine.finish_reload();
        Bag->CommitMagazine(GunIndex(Entry),Magazine.spent,Loaded);
    }
    Firearm.bReload = false;
    Firearm.Started = -1.f;
    LocalStart = -1.;
    GetOwner()->ForceNetUpdate();
}

void UGHRangedComponent::ClientRejectFirearm_Implementation(uint32 Request)
{
    if (Character().HeldItem()==EGHHeldItem::Firearm && Request==GunRequest)
    {
        Firearm.bReload = false;
        LocalStart = -1.;
    }
}

void UGHRangedComponent::AimFirearm(FVector Direction)
{
    if (Character().HeldItem()!=EGHHeldItem::Firearm || GetNetMode()!=NM_Client) return;
    const double Now = GetWorld()->GetTimeSeconds();
    const bool ChangedAim = Firearm.Sight.IsNearlyZero()!=Direction.IsNearlyZero();
    const bool Same = Firearm.Sight.Equals(Direction,.01);
    Firearm.Entry = Character().Hands().HeldEntry();
    Firearm.Sight = Direction;
    if (!ChangedAim && (Now < NextSight || (Same && Now < NextSight+.25))) return;
    NextSight = Now + .075;
    ServerGunSight(Firearm.Entry, Direction);
}

void UGHRangedComponent::ServerGunSight_Implementation(uint8 Entry, FVector_NetQuantizeNormal Direction)
{
    if (Character().HeldItem() != EGHHeldItem::Firearm || Character().Hands().HeldEntry() != Entry) return;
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
    // 瞄准方向可频繁变化，只有开始新动作时才用服务器时钟校正一次相位。
    if (Firearm.Started == Previous.Started && Firearm.Entry == Previous.Entry) return;
    const auto* Game = GetWorld()->GetGameState();
    const double Age = Game ? FMath::Max(0., Game->GetServerWorldTimeSeconds() - double(Firearm.Started)) : 0.;
    LocalStart = Firearm.Started < 0.f ? -1. : GetWorld()->GetTimeSeconds() - Age;
}
