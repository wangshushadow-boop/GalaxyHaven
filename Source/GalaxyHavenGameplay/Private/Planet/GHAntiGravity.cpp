#include "Planet/GHAntiGravity.h"
#include "Engine/World.h"
#include "Galaxy/GHPlanetTravel.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/Controller.h"
#include "GameFramework/GameStateBase.h"
#include "Inventory/GHInventoryComponent.h"
#include "Net/UnrealNetwork.h"
#include "Planet/GHPlanetCharacter.h"
#include "TimerManager.h"

UGHAntiGravity::UGHAntiGravity()
{
    SetIsReplicatedByDefault(true);
}

void UGHAntiGravity::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& Out) const
{
    Super::GetLifetimeReplicatedProps(Out);
    DOREPLIFETIME(UGHAntiGravity, Cell);
}

void UGHAntiGravity::EndPlay(const EEndPlayReason::Type Reason)
{
    GetWorld()->GetTimerManager().ClearTimer(PowerTimer);
    Super::EndPlay(Reason);
}

double UGHAntiGravity::SecondsLeft() const
{
    const auto* Game = GetWorld()->GetGameState();
    return Cell.Seconds(Game ? Game->GetServerWorldTimeSeconds() : GetWorld()->GetTimeSeconds());
}

uint64 UGHAntiGravity::EquippedPack() const
{
    const auto* Bag = UGHInventoryComponent::ForPlayer(*CastChecked<AGHPlanetCharacter>(GetOwner()));
    if (!Bag) return 0;
    const auto& Layout = Bag->GetSnapshot().Layout;
    if (!Layout.Slots.IsValidIndex(GH::Pack::BackSlot)) return 0;
    const auto& Back = Layout.Slots[GH::Pack::BackSlot];
    const auto* Item = GH::Pack::FindItem(Back.Item());
    return Item && Item->Key.Equals(TEXT("VoyagePack"), ESearchCase::CaseSensitive) ? Back.InstanceId : 0;
}

void UGHAntiGravity::Toggle()
{
    auto& Pawn = *CastChecked<AGHPlanetCharacter>(GetOwner());
    if (!Pawn.CanSendInput()) return;
    ServerSwitch(Pawn.ControlId(), !Active(), Pawn.Actions().Life(), Cell.Flight, EquippedPack());
}

void UGHAntiGravity::ClientNotice_Implementation(uint32 Control, const FText& Reason)
{
    auto& Pawn = *CastChecked<AGHPlanetCharacter>(GetOwner());
    if (Pawn.MatchesControl(Control)) Pawn.ShowToolFeedback(false, Reason, 2.);
}

void UGHAntiGravity::ServerSwitch_Implementation(uint32 Control, bool bEnable, int32 Life, uint32 Flight, uint64 Pack)
{
    auto& Pawn = *CastChecked<AGHPlanetCharacter>(GetOwner());
    if (Pawn.GetNetMode() != NM_DedicatedServer || !Pawn.IsPlayerControlled() ||
        !Pawn.MatchesControl(Control) || Life != Pawn.Actions().Life() || Flight != Cell.Flight ||
        bEnable == Active()) return;
    if (!bEnable) return Stop();
    if (!Pack || Pack != EquippedPack()) return ClientNotice(Control, INVTEXT("请先穿戴远航背包"));
    if (!Pawn.CanFlyHere()) return ClientNotice(Control, INVTEXT("反重力仅在资源星和获准访问的家园保护区外可用"));
    if (SecondsLeft() < 1.) return ClientNotice(Control, INVTEXT("电量不足，请在地面充电"));
    const auto* Travel = Pawn.GetController()->FindComponentByClass<UGHPlanetTravel>();
    if (!Travel || Travel->IsBoarding() || !Pawn.CanTakeOff())
        return ClientNotice(Control, INVTEXT("请结束当前动作，在稳固地面站立后起飞"));

    Pawn.Hands().StopUse();
    Pawn.StopJumping();
    const auto Previous = Cell;
    Cell.Set(EGHGravityMode::Powered, GetWorld()->GetTimeSeconds());
    OnRep_Cell(Previous);
    Pawn.ForceNetUpdate();
    // 没有移动包时也必须耗电、检查权限并自动关闭。
    GetWorld()->GetTimerManager().SetTimer(PowerTimer, this, &ThisClass::UpdatePower, .1f, true);
}

void UGHAntiGravity::OnRep_Cell(const FGHGravityCell& Previous)
{
    auto& Pawn = *CastChecked<AGHPlanetCharacter>(GetOwner());
    if (Pawn.GetLocalRole() == ROLE_SimulatedProxy || Pawn.IsPiloting() ||
        Active() == (Previous.Mode == EGHGravityMode::Powered)) return;
    auto& Move = *Pawn.GetCharacterMovement();
    if (Active())
    {
        Move.SetMovementMode(MOVE_Flying);
        Move.Velocity = -Move.GetGravityDirection() * 450.;
    }
    else if (Move.IsFlying()) Move.SetMovementMode(MOVE_Falling);
}

void UGHAntiGravity::Stop()
{
    if (!GetOwner()->HasAuthority() || !Active()) return;
    const auto Previous = Cell;
    Cell.Set(EGHGravityMode::Idle, GetWorld()->GetTimeSeconds());
    OnRep_Cell(Previous);
    GetOwner()->ForceNetUpdate();
}

void UGHAntiGravity::UpdatePower()
{
    auto& Pawn = *CastChecked<AGHPlanetCharacter>(GetOwner());
    const auto& Move = *Pawn.GetCharacterMovement();
    const double Now = GetWorld()->GetTimeSeconds();
    if (Active())
    {
        if (!Move.IsFlying() || !Pawn.IsPlayerControlled() || Pawn.Health() <= 0 || !EquippedPack() ||
            !Pawn.CanFlyHere() || (Move.GetCurrentAcceleration().Dot(Move.GetGravityDirection()) > 1. &&
                Pawn.HasGroundSupport(10.f))) return Stop();
        if (Cell.Seconds(Now) <= 0.)
        {
            Stop();
            ClientNotice(Pawn.ControlId(), INVTEXT("反重力电量耗尽，落地后自动充电"));
        }
        return;
    }
    const bool bFull = Cell.Seconds(Now) >= FGHGravityCell::Capacity;
    const auto Mode = !bFull && Move.IsMovingOnGround() ? EGHGravityMode::Charging : EGHGravityMode::Idle;
    Cell.Set(Mode, Now);
    if (bFull) GetWorld()->GetTimerManager().ClearTimer(PowerTimer);
}
