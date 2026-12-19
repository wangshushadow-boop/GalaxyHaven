#include "Mount/GHMountComponent.h"
#include "Planet/GHPlanetMovement.h"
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

bool UGHMountComponent::TryMount()
{
    if (bMounted || !CanSwitch()) return false;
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
        bMounted = false;
        GetOwner()->ForceNetUpdate();
    }
}

void UGHMountComponent::OnRep_Mounted()
{
    Changed.Broadcast(*CastChecked<AGHPlanetCharacter>(GetOwner()), bMounted);
}
