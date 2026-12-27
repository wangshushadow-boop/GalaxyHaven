#include "Mount/GHMountComponent.h"
#include "Planet/GHPlanetMovement.h"
#include "Debug/GHDebug.h"
#include "Planet/GHPlanetCharacter.h"
#include "Components/CapsuleComponent.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Net/UnrealNetwork.h"

UGHMountComponent::FMountChanged UGHMountComponent::Changed;

UGHMountComponent::UGHMountComponent()
{
    SetIsReplicatedByDefault(true);
}

void UGHMountComponent::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME(UGHMountComponent, bMounted);
    DOREPLIFETIME(UGHMountComponent, SeatSerial);
    DOREPLIFETIME(UGHMountComponent, bSeatDestroyed);
}

float UGHMountComponent::SpeedLimit() const
{
    const auto* Rider = CastChecked<AGHPlanetCharacter>(GetOwner());
    return CastChecked<UGHPlanetMovement>(Rider->GetCharacterMovement())->Rules().MoveMount;
}

bool UGHMountComponent::CanSwitch() const
{
    const auto* Rider = Cast<AGHPlanetCharacter>(GetOwner());
    if (!Rider || !Rider->HasAuthority() || Rider->GetNetMode() != NM_DedicatedServer ||
        !Rider->IsPlayerControlled() || Rider->Health() <= 0 || Rider->bIsCrouched ||
        Rider->GetTraversal() != EGHTraversal::None) return false;

    const auto* Movement = Rider->GetCharacterMovement();
    if (!Movement->IsMovingOnGround() || Movement->bWantsToCrouch) return false;

    // 地形或地基可能刚被移除，沿当前球面重力重新检测脚下支撑，不使用上帧缓存。
    const auto* Capsule = Rider->GetCapsuleComponent();
    const FVector Position = Capsule->GetComponentLocation();
    FFindFloorResult Floor;
    Movement->FindFloor(Position, Floor, false);
    const float Clearance = CastChecked<UGHPlanetMovement>(Movement)->Rules().MoveMountFloor;
    if (!Floor.IsWalkableFloor() || Floor.GetDistanceToFloor() > Clearance) return false;

    // 轮组在原有胶囊内展开、收起。全程不移动角色，也不允许在已被填埋的位置切换。
    return !Rider->GetWorld()->OverlapBlockingTestByChannel(Position, Capsule->GetComponentQuat(),
        Capsule->GetCollisionObjectType(), Capsule->GetCollisionShape(),
        FCollisionQueryParams(SCENE_QUERY_STAT(MountClearance), false, Rider),
        FCollisionResponseParams(Capsule->GetCollisionResponseToChannels()));
}

bool UGHMountComponent::CanHoldBow() const
{
    return HasSeat() && bHandsFree && SeatWeapon == EGHHeldItem::Bow && GH::Debug::Read(GetWorld(),EGHParam::BowSeat) > 0.;
}

bool UGHMountComponent::AllowsBow(FVector Direction) const
{
    if (!bMounted || !CanHoldBow() || !Direction.IsNormalized()) return false;
    const auto* Rider = CastChecked<AGHPlanetCharacter>(GetOwner());
    // 车轮沿角色前向，俯仰和偏航均相对于当前球面切平面。
    const FVector Up = -Rider->GetCharacterMovement()->GetGravityDirection();
    const FVector Forward = FVector::VectorPlaneProject(Rider->GetActorForwardVector(),Up).GetSafeNormal();
    const FVector Aim = FVector::VectorPlaneProject(Direction,Up).GetSafeNormal();
    return !Forward.IsNearlyZero() && !Aim.IsNearlyZero() &&
        Aim.Dot(Forward) >= FMath::Cos(FMath::DegreesToRadians(GH::Debug::Read(GetWorld(),EGHParam::BowYaw))) &&
        FMath::Abs(Direction.Dot(Up)) <= FMath::Sin(FMath::DegreesToRadians(GH::Debug::Read(GetWorld(),EGHParam::BowPitch)));
}

void UGHMountComponent::EndPlay(const EEndPlayReason::Type Reason)
{
    if (GetOwner() && GetOwner()->HasAuthority()) DestroySeat();
    Super::EndPlay(Reason);
}

void UGHMountComponent::DestroySeat()
{
    if (bSeatDestroyed || !GetOwner()->HasAuthority()) return;
    bSeatDestroyed = true;
    if (bMounted) ForceDismount();
    else GetOwner()->ForceNetUpdate();
}

bool UGHMountComponent::TryMount()
{
    if (!HasSeat() || bMounted || !CanSwitch() || SeatSerial >= MAX_int32-1) return false;
    auto* Rider = CastChecked<AGHPlanetCharacter>(GetOwner());
    if (Rider->HeldItem() != EGHHeldItem::Empty && (Rider->HeldItem() != EGHHeldItem::Bow || !CanHoldBow()))
        return false;
    Rider->Hands().StopUse();
    ++SeatSerial;
    bMounted = true;
    GetOwner()->ForceNetUpdate();
    return true;
}

bool UGHMountComponent::TryDismount()
{
    if (!bMounted || !CanSwitch()) return false;
    ForceDismount();
    return true;
}

void UGHMountComponent::ForceDismount()
{
    if (bMounted && GetOwner()->HasAuthority())
    {
        CastChecked<AGHPlanetCharacter>(GetOwner())->Hands().StopUse();
        ++SeatSerial;
        bMounted = false;
        GetOwner()->ForceNetUpdate();
    }
}

void UGHMountComponent::OnRep_Mounted()
{
    auto& Rider = *CastChecked<AGHPlanetCharacter>(GetOwner());
    if (Rider.IsLocallyControlled()) Rider.Ranged().CancelBow();
    Changed.Broadcast(Rider, bMounted);
}
