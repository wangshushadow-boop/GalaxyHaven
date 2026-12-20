#include "Planet/GHEquipment.h"
#include "Combat/GHArrow.h"
#include "Combat/GHBeast.h"
#include "Combat/GHRangedWeapons.h"
#include "Components/SceneComponent.h"
#include "Debug/GHDebug.h"
#include "GameFramework/Controller.h"
#include "Inventory/GHInventoryComponent.h"
#include "Planet/GHPlanetCharacter.h"
#include "TimerManager.h"

UGHEquipmentComponent::FOnSurfaceHit UGHEquipmentComponent::SurfaceHit;

namespace
{
    constexpr int32 GunCount = int32(GH::Pack::EEntry::LongPistol) - int32(GH::Pack::EEntry::Rifle) + 1;

    int32 GunIndex(const FGHHandState& State)
    {
        const int32 Index = int32(State.Entry) - int32(GH::Pack::EEntry::Rifle);
        return State.Item == EGHHeldItem::Firearm && Index >= 0 && Index < GunCount
            ? Index : INDEX_NONE;
    }

    UGHInventoryComponent* AmmoBag(const AGHPlanetCharacter& Pawn)
    {
        const auto* PC = Pawn.GetController();
        return PC ? PC->FindComponentByClass<UGHInventoryComponent>() : nullptr;
    }

    bool HasAmmo(const AGHPlanetCharacter& Pawn)
    {
        const auto* Bag = AmmoBag(Pawn);
        return Bag && Bag->AmmoCount() > 0;
    }
}

int32 UGHEquipmentComponent::MagazineSize() const
{
    if (GunIndex(State) == INDEX_NONE) return 0;
    const auto* Gun = GH::Pack::FindRanged(GH::Pack::EEntry(State.Entry));
    return Gun ? int32(GH::Debug::Read(GetWorld(), Gun->Capacity)) : 0;
}

int32 UGHEquipmentComponent::Rounds() const
{
    static_assert(UE_ARRAY_COUNT(Spent) == GunCount);
    const int32 Index = GunIndex(State);
    return Index == INDEX_NONE ? 0 : FMath::Max(0, MagazineSize() - Spent[Index]);
}

bool UGHEquipmentComponent::Reloading() const
{
    return State.Item == EGHHeldItem::Firearm && State.bReload && LocalStart >= 0. &&
        GetWorld()->GetTimeSeconds() - LocalStart < GunDuration();
}

void UGHEquipmentComponent::UseFirearm(FVector Direction, bool bReload)
{
    const auto* Pawn = CastChecked<AGHPlanetCharacter>(GetOwner());
    if (GetNetMode()!=NM_Client || !Pawn->IsLocallyControlled() || GunIndex(State)==INDEX_NONE ||
        GunRequest==uint32(MAX_int32) || Pawn->Health()<=0 ||
        Reloading() || !Pawn->Actions().Allows(EGHMotion::Tool) || bCarrying ||
        Pawn->GetTraversal()!=EGHTraversal::None || Pawn->Mount().IsMounted()) return;
    // 翻滚等动作可能取消自动装填，空匣再次按开火也能接回换弹。
    const int32 Remaining = Rounds();
    if (!Remaining) bReload = true;
    if (bReload ? (Remaining==MagazineSize() || !HasAmmo(*Pawn)) : !Direction.IsNormalized()) return;
    const double Now = GetWorld()->GetTimeSeconds();
    if (Now < NextFire) return;
    // 本机只预测动作，弹匣和伤害等待服务端回执。
    StartFirearm(Direction,bReload);
    ServerFirearm(State.Entry,Pawn->Actions().Life(),++GunRequest,bReload,Direction);
}

void UGHEquipmentComponent::StartFirearm(FVector Direction, bool bReload)
{
    LocalStart = GetWorld()->GetTimeSeconds();
    State.Started = float(LocalStart);
    State.bReload = bReload;
    const auto& Gun = *GH::Pack::FindRanged(GH::Pack::EEntry(State.Entry));
    State.GunSeconds = float(GH::Debug::Read(GetWorld(), bReload ? Gun.ReloadMs : Gun.IntervalMs) * .001);
    State.Target = BowOrigin() + Direction*1000.;
    ActiveCue.Gesture = EGHWorkGesture::None;
    if (!bReload) NextFire = LocalStart + GunDuration();
    if (GetOwner()->HasAuthority())
    {
        State.GestureBarrier = GestureSerial;
        GetOwner()->ForceNetUpdate();
    }
}

bool UGHEquipmentComponent::CanUseFirearm(uint8 Entry, int32 Life) const
{
    const auto* Pawn = CastChecked<AGHPlanetCharacter>(GetOwner());
    const auto* Bag = AmmoBag(*Pawn);
    return GunIndex(State)!=INDEX_NONE && State.Entry==Entry && Pawn->IsPlayerControlled() &&
        Bag && Bag->GetSnapshot().Layout.Has(GH::Pack::EEntry(Entry)) && Life==Pawn->Actions().Life() &&
        Pawn->Health()>0 && Pawn->GetTraversal()==EGHTraversal::None && IsValid(&Pawn->Mount()) &&
        !Pawn->Mount().IsMounted() && Pawn->Actions().Allows(EGHMotion::Tool) && !bCarrying;
}

void UGHEquipmentComponent::ServerFirearm_Implementation(uint8 Entry, int32 Life, uint32 Request,
    bool bReload, FVector_NetQuantizeNormal Direction)
{
    // 开火与装填共用可靠通道。拒绝过的请求也不能等冷却结束后再次执行。
    if (Request<=GunRequest || Request>uint32(MAX_int32)) return;
    GunRequest = Request;
    auto* Pawn = CastChecked<AGHPlanetCharacter>(GetOwner());
    // 自动换弹回执到达前的重复按键不能打断已开始的换弹动作。
    if (State.bReload && Entry == State.Entry && Life == Pawn->Actions().Life())
    {
        ClientAutoReload(Entry,Life,State.Started,State.GunSeconds);
        return;
    }
    if (!CanUseFirearm(Entry,Life) || GetWorld()->GetTimeSeconds()<NextFire ||
        (bReload ? (Rounds()==MagazineSize() || !HasAmmo(*Pawn)) : (!Rounds() || !AllowsShot(Direction))))
        return ClientRejectFirearm(Request);

    if (bReload) return StartReload(Entry,Life);
    StartFirearm(Direction.GetSafeNormal(),false);
    const int32 Index = GunIndex(State);
    ++Spent[Index];
    ++GunShots;
    QueueAutoReload();
    const FVector Origin = BowOrigin();
    const FVector Ray = Direction.GetSafeNormal();
    double Distance;
    FHitResult Surface;
    const auto& Gun = *GH::Pack::FindRanged(GH::Pack::EEntry(Entry));
    auto* Beast = GH::Archery::Trace(*Pawn,Origin,Ray,GH::Debug::Read(GetWorld(),Gun.RangeCm),
        GH::Debug::Read(GetWorld(),Gun.RadiusCm),Distance,&Surface);
    if (Beast) Beast->RangedHit(*Pawn,Origin + Ray*Distance,int32(GH::Debug::Read(GetWorld(),Gun.Damage)),
        GunShots,EGHImpactSource::Firearm,Ray,GH::Pack::EEntry(Entry)==GH::Pack::EEntry::LongPistol);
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

void UGHEquipmentComponent::MulticastSurfaceHit_Implementation(AActor* Moving, FVector_NetQuantize10 Point,
    FVector_NetQuantizeNormal Normal)
{
    if (GetNetMode()!=NM_Client) return;
    const FTransform Pose = Moving ? Moving->GetActorTransform() : FTransform::Identity;
    SurfaceHit.Broadcast(*CastChecked<AGHPlanetCharacter>(GetOwner()),Pose.TransformPosition(Point),
        Pose.TransformVectorNoScale(Normal).GetSafeNormal());
}

void UGHEquipmentComponent::QueueAutoReload()
{
    // 最后一枪先播完后坐和回正。切枪时 StopUse 清除这个计时器，再次装备空枪会重新排队。
    auto* Pawn = CastChecked<AGHPlanetCharacter>(GetOwner());
    if (Rounds() || !HasAmmo(*Pawn)) return;
    const auto Callback = FTimerDelegate::CreateUObject(this,&UGHEquipmentComponent::AutoReload,State.Entry,Pawn->Actions().Life());
    const float Delay = FMath::Max(.01f,float(NextFire - GetWorld()->GetTimeSeconds()));
    GetWorld()->GetTimerManager().SetTimer(ReloadTimer,Callback,Delay,false);
}

void UGHEquipmentComponent::AutoReload(uint8 Entry, int32 Life)
{
    const auto* Pawn = CastChecked<AGHPlanetCharacter>(GetOwner());
    if (State.bReload || !CanUseFirearm(Entry,Life) || Rounds() || !HasAmmo(*Pawn)) return;
    StartReload(Entry,Life);
    // 持枪者平时预测动作，装备状态只复制给旁观者，自动换弹需单独通知持枪者。
    ClientAutoReload(Entry,Life,State.Started,State.GunSeconds);
}

void UGHEquipmentComponent::StartReload(uint8 Entry, int32 Life)
{
    StartFirearm(GetOwner()->GetActorForwardVector(),true);
    const auto Callback = FTimerDelegate::CreateUObject(this,&UGHEquipmentComponent::FinishReload,Entry,Life);
    GetWorld()->GetTimerManager().SetTimer(ReloadTimer,Callback,GunDuration(),false);
}

void UGHEquipmentComponent::ClientAutoReload_Implementation(uint8 Entry, int32 Life, float Started, float Duration)
{
    const auto* Pawn = CastChecked<AGHPlanetCharacter>(GetOwner());
    if (State.Entry!=Entry || Pawn->Actions().Life()!=Life || Pawn->Health()<=0) return;
    const FGHHandState Previous = State;
    State.bReload = true;
    State.Started = Started;
    State.GunSeconds = Duration;
    ActiveCue.Gesture = EGHWorkGesture::None;
    OnRep_State(Previous);
}

void UGHEquipmentComponent::FinishReload(uint8 Entry, int32 Life)
{
    if (!State.bReload || State.Entry!=Entry) return;
    // 动作结束才扣备弹。按缺口装填，剩余不足一匣时只装实际取到的数量。
    if (CanUseFirearm(Entry,Life))
    {
        auto* Bag = AmmoBag(*CastChecked<AGHPlanetCharacter>(GetOwner()));
        const int32 Capacity = MagazineSize();
        const int32 Missing = Capacity - Rounds();
        Spent[GunIndex(State)] = uint8(Missing - Bag->TakeAmmo(Missing));
    }
    State.bReload = false;
    State.Started = -1.f;
    LocalStart = -1.;
    GetOwner()->ForceNetUpdate();
}

void UGHEquipmentComponent::ClientRejectFirearm_Implementation(uint32 Request)
{
    if (State.Item==EGHHeldItem::Firearm && Request==GunRequest)
    {
        State.bReload = false;
        LocalStart = -1.;
    }
}

void UGHEquipmentComponent::AimFirearm(FVector Direction)
{
    if (State.Item!=EGHHeldItem::Firearm || GetNetMode()!=NM_Client) return;
    const double Now = GetWorld()->GetTimeSeconds();
    const bool ChangedAim = State.GunSight.IsNearlyZero()!=Direction.IsNearlyZero();
    const bool Same = State.GunSight.Equals(Direction,.01);
    State.GunSight = Direction;
    if (!ChangedAim && (Now < NextSight || (Same && Now < NextSight+.25))) return;
    NextSight = Now + .075;
    ServerGunSight(State.Entry,Direction);
}

void UGHEquipmentComponent::ServerGunSight_Implementation(uint8 Entry, FVector_NetQuantizeNormal Direction)
{
    if (State.Item==EGHHeldItem::Firearm && State.Entry==Entry && (Direction.IsNearlyZero() || AllowsShot(Direction)))
        State.GunSight = Direction;
}
