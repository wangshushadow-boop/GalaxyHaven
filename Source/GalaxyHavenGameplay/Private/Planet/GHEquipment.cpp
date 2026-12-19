#include "Planet/GHEquipment.h"
#include "Planet/GHPlanetCharacter.h"
#include "Inventory/GHInventoryComponent.h"
#include "GameFramework/Controller.h"
#include "GameFramework/GameStateBase.h"
#include "Net/UnrealNetwork.h"

namespace
{
    float UseDuration(EGHHeldItem Item)
    {
        switch (Item)
        {
        case EGHHeldItem::Pickaxe: return .70f;
        case EGHHeldItem::Shovel: return .84f;
        case EGHHeldItem::Drill: return .94f;
        case EGHHeldItem::BlockGun: return .38f;
        default: return 0.f;
        }
    }
}

UGHEquipmentComponent::UGHEquipmentComponent()
{
    SetIsReplicatedByDefault(true);
}

void UGHEquipmentComponent::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME_CONDITION(UGHEquipmentComponent, State, COND_SimulatedOnly);
    DOREPLIFETIME(UGHEquipmentComponent, WearMask);
    DOREPLIFETIME_CONDITION(UGHEquipmentComponent, bCarrying, COND_SimulatedOnly);
}

void UGHEquipmentComponent::SetWorn(uint8 Mask, bool bSurvey)
{
    // 低 8 位沿用穿戴部位，第 9 位同时控制勘探背包的两只侧袋。
    const uint16 Next = Mask | (bSurvey ? 0x100 : 0);
    if (GetOwner()->HasAuthority() && WearMask != Next)
    {
        WearMask = Next;
        GetOwner()->ForceNetUpdate();
    }
}

void UGHEquipmentComponent::OnRep_Worn()
{
    Changed.ExecuteIfBound(*CastChecked<AGHPlanetCharacter>(GetOwner()));
}

bool UGHEquipmentComponent::SetHeld(EGHHeldItem Item)
{
    if (Item > EGHHeldItem::BlockGun || Item == State.Item) return false;
    if (Item != EGHHeldItem::Empty)
    {
        const auto* Controller = CastChecked<AGHPlanetCharacter>(GetOwner())->GetController();
        const auto* Bag = Controller ? Controller->FindComponentByClass<UGHInventoryComponent>() : nullptr;
        using GH::Pack::EEntry;
        if (Bag && !Bag->GetSnapshot().Layout.Has(EEntry(int32(EEntry::Dig)+int32(Item)-1))) return false;
    }
    StopUse();
    State.Item = Item;
    if (GetOwner()->HasAuthority()) GetOwner()->ForceNetUpdate();
    else Changed.ExecuteIfBound(*CastChecked<AGHPlanetCharacter>(GetOwner()));
    return true;
}

void UGHEquipmentComponent::StartUse(FVector Target)
{
    const auto* Pawn = CastChecked<AGHPlanetCharacter>(GetOwner());
    if (State.Item == EGHHeldItem::Empty || !Pawn->Actions().Allows(EGHMotion::Tool) || Target.ContainsNaN()) return;
    State.Target = Target;
    const double Now = GetWorld()->GetTimeSeconds();
    const double Duration = UseDuration(State.Item);
    const double Phase = LocalStart < 0. ? 1. : (Now-LocalStart)/Duration;
    // 连点时先完成当前挥动，避免一直卡在起手。连射可从举枪姿势直接接后坐。
    const bool bGun = State.Item == EGHHeldItem::BlockGun;
    if (Phase < (bGun ? .49 : .90)) return;
    LocalGesture = EGHWorkGesture::None;
    LocalStart = bGun && Phase < .75 ? Now-.21*Duration : Now;
    State.Started = float(LocalStart);
    if (GetOwner()->HasAuthority()) GetOwner()->ForceNetUpdate();
}

void UGHEquipmentComponent::PreviewCarry(bool bEnable)
{
    const auto* Pawn = CastChecked<AGHPlanetCharacter>(GetOwner());
    if (!Pawn->IsLocallyControlled() || bCarrying == bEnable) return;
    bCarrying = bEnable;
    if (!Pawn->HasAuthority()) ServerCarry(bEnable);
}

void UGHEquipmentComponent::ServerCarry_Implementation(bool bEnable)
{
    bCarrying = bEnable && CastChecked<AGHPlanetCharacter>(GetOwner())->Actions().Allows(EGHMotion::Tool);
}

void UGHEquipmentComponent::ShowGesture_Implementation(EGHWorkGesture Gesture)
{
    if (GetNetMode() == NM_DedicatedServer ||
        !CastChecked<AGHPlanetCharacter>(GetOwner())->Actions().Allows(EGHMotion::Interact)) return;
    if (Gesture == LocalGesture && GetWorld()->GetTimeSeconds()-GestureStart < .40) return;
    LocalGesture = Gesture;
    GestureStart = GetWorld()->GetTimeSeconds();
}

EGHWorkGesture UGHEquipmentComponent::GetGesture(float& Age) const
{
    Age = float(GetWorld()->GetTimeSeconds() - GestureStart);
    return LocalGesture;
}

void UGHEquipmentComponent::StopUse()
{
    LocalGesture = EGHWorkGesture::None;
    LocalStart = -1.;
    State.Started = -1.f;
}

void UGHEquipmentComponent::OnRep_State(const FGHHandState& Previous)
{
    if (State.Item != Previous.Item) Changed.ExecuteIfBound(*CastChecked<AGHPlanetCharacter>(GetOwner()));
    // 只在收到动作时校时。随后使用客户端单调时间，避免时钟修正导致骨骼倒放。
    const auto* Game = GetWorld()->GetGameState();
    const double Age = Game ? FMath::Max(0.,Game->GetServerWorldTimeSeconds() - double(State.Started)) : 0.;
    LocalStart = State.Started < 0.f ? -1. : GetWorld()->GetTimeSeconds() - Age;
}

bool UGHEquipmentComponent::GetUse(float& Phase, FVector& Target) const
{
    if (LocalStart < 0.) return false;
    const double Elapsed = GetWorld()->GetTimeSeconds() - LocalStart;
    const float Duration = UseDuration(State.Item);
    if (Elapsed < 0. || Elapsed >= Duration) return false;
    Phase = float(Elapsed / Duration);
    Target = State.Target;
    return true;
}
