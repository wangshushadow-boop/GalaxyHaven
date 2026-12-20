#include "Planet/GHEquipment.h"
#include "Combat/GHArrow.h"
#include "Combat/GHBeast.h"
#include "Combat/GHRangedWeapons.h"
#include "Debug/GHDebug.h"
#include "GameFramework/Controller.h"
#include "Inventory/GHInventoryComponent.h"
#include "Planet/GHPlanetCharacter.h"
#include "TimerManager.h"

namespace
{
    constexpr int32 GunCount = int32(GH::Pack::EEntry::LongPistol) - int32(GH::Pack::EEntry::Rifle) + 1;

    int32 GunIndex(const FGHHandState& State)
    {
        const int32 Index = int32(State.Entry) - int32(GH::Pack::EEntry::Rifle);
        return State.Item == EGHHeldItem::Firearm && Index >= 0 && Index < GunCount
            ? Index : INDEX_NONE;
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
    if (bReload ? Rounds()==MagazineSize() : (!Rounds() || !Direction.IsNormalized())) return;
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
    const auto* PC = Pawn->GetController();
    const auto* Bag = PC ? PC->FindComponentByClass<UGHInventoryComponent>() : nullptr;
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
    if (!CanUseFirearm(Entry,Life) || GetWorld()->GetTimeSeconds()<NextFire ||
        GetWorld()->GetTimerManager().IsTimerActive(ReloadTimer) ||
        (bReload ? Rounds()==MagazineSize() : (!Rounds() || !AllowsShot(Direction))))
        return ClientRejectFirearm(Request);

    auto* Pawn = CastChecked<AGHPlanetCharacter>(GetOwner());
    StartFirearm(bReload ? Pawn->GetActorForwardVector() : Direction.GetSafeNormal(),bReload);
    if (bReload)
    {
        const auto Callback = FTimerDelegate::CreateUObject(this,&UGHEquipmentComponent::FinishReload,Entry,Life);
        GetWorld()->GetTimerManager().SetTimer(ReloadTimer,Callback,GunDuration(),false);
        return;
    }
    const int32 Index = GunIndex(State);
    ++Spent[Index];
    ++GunShots;
    const FVector Origin = BowOrigin();
    const FVector Ray = Direction.GetSafeNormal();
    double Distance;
    const auto& Gun = *GH::Pack::FindRanged(GH::Pack::EEntry(Entry));
    auto* Beast = GH::Archery::Trace(*Pawn,Origin,Ray,GH::Debug::Read(GetWorld(),Gun.RangeCm),
        GH::Debug::Read(GetWorld(),Gun.RadiusCm),Distance);
    if (Beast) Beast->RangedHit(*Pawn,Origin + Ray*Distance,int32(GH::Debug::Read(GetWorld(),Gun.Damage)),
        GunShots,EGHImpactSource::Firearm);
}

void UGHEquipmentComponent::FinishReload(uint8 Entry, int32 Life)
{
    if (!State.bReload || State.Entry!=Entry) return;
    if (CanUseFirearm(Entry,Life)) Spent[GunIndex(State)] = 0;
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
