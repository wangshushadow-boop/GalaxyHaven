#include "Galaxy/GHShipComponent.h"
#include "Components/CapsuleComponent.h"
#include "Engine/World.h"
#include "Facility/GHFieldStation.h"
#include "Galaxy/GHPlanetTravel.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "Home/GHHome.h"
#include "Planet/GHGroundTransfer.h"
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
    if (Pilot && !Pilot->IsShipLanding() && Pilot->IsLocallyControlled() && Session)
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
    auto* Session = PC->FindComponentByClass<UGHPlayerSession>();
    if (!bLaunch)
    {
        // 允许本次航程中因扣油过期的日志，拒绝上一次起飞的迟到请求。
        if (Session && Revision >= LaunchRevision && Revision <= Session->State().Revision)
            Pilot->SetShipPhase(EGHShipPhase::Landing);
        return;
    }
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
    LaunchRevision = Session->State().Revision;
    Pilot->SetShipPhase(EGHShipPhase::Flying);
    GetWorld()->GetTimerManager().SetTimer(Pilot->ShipTimer, this, &ThisClass::ContinueFlight, 10.f, true);
}

void UGHShipComponent::ContinueFlight()
{
    auto* Pilot = CastChecked<APlayerController>(GetOwner())->GetPawn<AGHPlanetCharacter>();
    if (!Pilot || Pilot->ShipPhase != EGHShipPhase::Flying) return;
    auto* Session = GetOwner()->FindComponentByClass<UGHPlayerSession>();
    if (Pilot->Health() > 0 && Pilot->GetCharacterMovement()->IsFlying() &&
        GH::Home::Allowed(*Pilot, EGHHomeRight::Visit) && Session && Session->BurnFuel(1)) return;
    Pilot->SetShipPhase(EGHShipPhase::Landing);
    ClientNotice(INVTEXT("燃油不足或无法续航，正在自动降落"));
}

void AGHPlanetCharacter::SetShipPhase(EGHShipPhase Next)
{
    if (!HasAuthority() || ShipPhase == Next) return;
    GetWorldTimerManager().ClearTimer(ShipTimer);
    const auto Previous = ShipPhase;
    ShipPhase = Next;
    if (IsShipLanding())
    {
        LandingCheckpoint = GetActorLocation();
        LandingProgressTime = GetWorld()->GetTimeSeconds();
        bLandingAtSpawn = false;
        GetWorldTimerManager().SetTimer(ShipTimer, this, &ThisClass::CheckShipLanding, .2f, true);
    }
    OnRep_ShipPhase(Previous);
    ForceNetUpdate();
}

void AGHPlanetCharacter::CheckShipLanding()
{
    if (!IsShipLanding()) return;
    if (!IsPlayerControlled() || Health() <= 0) return SetShipPhase(EGHShipPhase::Grounded);
    auto& Move = *GetCharacterMovement();
    if (Move.IsMovingOnGround() && HasGroundSupport(6.f)) return SetShipPhase(EGHShipPhase::Grounded);

    const double Now = GetWorld()->GetTimeSeconds();
    if ((GetActorLocation() - LandingCheckpoint).Dot(Move.GetGravityDirection()) >= 1.)
    {
        LandingCheckpoint = GetActorLocation();
        LandingProgressTime = Now;
        return;
    }
    // 缺少移动包时也由专服推进 UE 碰撞。卡在不可站立表面时，复用本星的落点同步和胶囊复核。
    if (Now - LandingProgressTime < 3.)
    {
        Move.bForceNextFloorCheck = true;
        Move.ForcePositionUpdate(.2f);
        return;
    }
    if (!GH::Home::Allowed(*this, EGHHomeRight::Visit)) return;
    // 传送准备跨帧进行。切换到备用区后不能再用原区请求覆盖握手。
    using namespace GH::Planet;
    const auto Result = TransferToGround(*this, bLandingAtSpawn ? LandingPose : GetActorTransform(), true);
    if (Result == EGroundTransfer::Blocked) bLandingAtSpawn = true;
    if (Result != EGroundTransfer::Moved) return;
    LandingCheckpoint = GetActorLocation();
    LandingProgressTime = Now;
    Move.SetMovementMode(MOVE_Falling);
}

void AGHPlanetCharacter::OnRep_ShipPhase(EGHShipPhase Previous)
{
    auto& Move = *GetCharacterMovement();
    const auto* Defaults = Move.GetClass()->GetDefaultObject<UCharacterMovementComponent>();
    Move.MaxFlySpeed = IsPiloting() ? 1600.f : Defaults->MaxFlySpeed;
    Move.BrakingDecelerationFlying = IsPiloting() ? 1600.f : Defaults->BrakingDecelerationFlying;
    if (GetLocalRole() != ROLE_SimulatedProxy)
    {
        if (ShipPhase == EGHShipPhase::Flying)
        {
            StopJumping();
            Move.SetMovementMode(MOVE_Flying);
            Move.Velocity = -Move.GetGravityDirection() * 550.;
        }
        else if (IsShipLanding() || (Move.IsFlying() && !AntiGravity().Active()))
        {
            Move.StopMovementImmediately();
            Move.SetMovementMode(MOVE_Falling);
        }
    }
    const bool bWasPiloting = Previous != EGHShipPhase::Grounded;
    if (!HasAuthority() && bWasPiloting != IsPiloting())
        UGHShipComponent::Changed.Broadcast(*this, IsPiloting());
}
