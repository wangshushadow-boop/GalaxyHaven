#include "Galaxy/GHShipComponent.h"
#include "Components/CapsuleComponent.h"
#include "Engine/World.h"
#include "Facility/GHFieldStation.h"
#include "Galaxy/GHPlanetTravel.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "Home/GHHome.h"
#include "Planet/GHPlanetCharacter.h"
#include "Players/GHPlayerSession.h"
#include "TimerManager.h"

UGHShipComponent::FShipChanged UGHShipComponent::Changed;

UGHShipComponent::UGHShipComponent()
{
    SetIsReplicatedByDefault(true);
}

void UGHShipComponent::Toggle()
{
    auto* Pilot = CastChecked<APlayerController>(GetOwner())->GetPawn<AGHPlanetCharacter>();
    const auto* Session = GetOwner()->FindComponentByClass<UGHPlayerSession>();
    if (Pilot && Pilot->IsLocallyControlled() && Session)
        ServerPilot(Pilot, Pilot->Actions().Life(), !Pilot->IsPiloting(), Session->State().Revision);
}

void UGHShipComponent::ClientNotice_Implementation(const FText& Reason)
{
    if (auto* Pilot = CastChecked<APlayerController>(GetOwner())->GetPawn<AGHPlanetCharacter>())
        Pilot->ShowToolFeedback(false, Reason, 2.);
}

void UGHShipComponent::ServerPilot_Implementation(AGHPlanetCharacter* Pilot, int32 Life, bool bLaunch, int32 Revision)
{
    auto* PC = CastChecked<APlayerController>(GetOwner());
    if (GetNetMode() != NM_DedicatedServer || !IsValid(Pilot) || PC->GetPawn() != Pilot ||
        Pilot->GetController() != PC || Life != Pilot->Actions().Life() || Pilot->IsPiloting() == bLaunch) return;
    // 降落不依赖可能已被定时扣油推进的日志版本。
    if (!bLaunch) return Pilot->SetShipFlight(false);
    auto* Session = PC->FindComponentByClass<UGHPlayerSession>();
    const auto* Travel = PC->FindComponentByClass<UGHPlanetTravel>();
    if (!Session || !Session->IsBound() || !Travel || Travel->IsBoarding() || Revision != Session->State().Revision)
        return ClientNotice(INVTEXT("会话变更或正在登船，请稍后重试"));
    if (!Session->State().Ship.bOwned) return ClientNotice(INVTEXT("请先在主星星港购买飞船"));
    if (!Session->State().Ship.Fuel) return ClientNotice(INVTEXT("燃油不足，请在星港补给"));
    if (!Pilot->CanFlyHere() && !(AGHFieldStation::AtPort(*Pilot) && GH::Home::Allowed(*Pilot, EGHHomeRight::Visit)))
        return ClientNotice(INVTEXT("请到星港或资源星、家园的保护区外起飞"));
    if (!Pilot->CanTakeOff() || Pilot->HeldItem() != EGHHeldItem::Empty)
        return ClientNotice(INVTEXT("请收起装备并在稳固地面站好后起飞"));

    const auto* Capsule = Pilot->GetCapsuleComponent();
    const FVector Start = Capsule->GetComponentLocation();
    const FVector End = Start - Pilot->GetCharacterMovement()->GetGravityDirection() * 100.;
    if (GetWorld()->SweepTestByChannel(Start, End, Capsule->GetComponentQuat(), Capsule->GetCollisionObjectType(),
        Capsule->GetCollisionShape(), FCollisionQueryParams(SCENE_QUERY_STAT(ShipLaunch), false, Pilot),
        FCollisionResponseParams(Capsule->GetCollisionResponseToChannels())))
        return ClientNotice(INVTEXT("上方空间不足，无法起飞"));

    // 先持久化下一段航程的燃油。悬停、没有移动包也按同一专服时钟计费。
    if (!Session->BurnFuel(1)) return ClientNotice(INVTEXT("燃油结算失败，未起飞"));
    Pilot->SetShipFlight(true);
    GetWorld()->GetTimerManager().SetTimer(Pilot->FuelTimer, this, &ThisClass::ContinueFlight, 10.f, true);
}

void UGHShipComponent::ContinueFlight()
{
    auto* Pilot = CastChecked<APlayerController>(GetOwner())->GetPawn<AGHPlanetCharacter>();
    if (!Pilot || !Pilot->IsPiloting()) return;
    auto* Session = GetOwner()->FindComponentByClass<UGHPlayerSession>();
    if (Pilot->Health() > 0 && Pilot->GetCharacterMovement()->IsFlying() &&
        GH::Home::Allowed(*Pilot, EGHHomeRight::Visit) && Session && Session->BurnFuel(1)) return;
    Pilot->SetShipFlight(false);
    ClientNotice(INVTEXT("燃油不足或无法续航，正在自动降落"));
}

void AGHPlanetCharacter::SetShipFlight(bool bActive)
{
    if (!HasAuthority() || bPiloting == bActive) return;
    if (!bActive) GetWorldTimerManager().ClearTimer(FuelTimer);
    bPiloting = bActive;
    OnRep_Piloting();
    ForceNetUpdate();
}

void AGHPlanetCharacter::OnRep_Piloting()
{
    auto& Move = *GetCharacterMovement();
    const auto* Defaults = Move.GetClass()->GetDefaultObject<UCharacterMovementComponent>();
    Move.MaxFlySpeed = bPiloting ? 1600.f : Defaults->MaxFlySpeed;
    Move.BrakingDecelerationFlying = bPiloting ? 1600.f : Defaults->BrakingDecelerationFlying;
    if (GetLocalRole() != ROLE_SimulatedProxy)
    {
        if (bPiloting)
        {
            StopJumping();
            Move.SetMovementMode(MOVE_Flying);
            Move.Velocity = -Move.GetGravityDirection() * 550.;
        }
        else if (Move.IsFlying() && !AntiGravity().Active())
        {
            Move.StopMovementImmediately();
            Move.SetMovementMode(MOVE_Falling);
        }
    }
    if (!HasAuthority()) UGHShipComponent::Changed.Broadcast(*this, bPiloting);
}
