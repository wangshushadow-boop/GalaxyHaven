#include "Planet/GHEquipment.h"
#include "Planet/GHPlanetCharacter.h"
#include "Debug/GHDebug.h"
#include "Inventory/GHInventoryComponent.h"
#include "Inventory/GHHandSlots.h"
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
        case EGHHeldItem::Sword: return .55f;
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
    DOREPLIFETIME(UGHEquipmentComponent, Shots);
    DOREPLIFETIME_CONDITION(UGHEquipmentComponent, Bow, COND_SimulatedOnly);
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
    if (Item > EGHHeldItem::Bow || Item == State.Item) return false;
    if (Item != EGHHeldItem::Empty)
    {
        const auto* Controller = CastChecked<AGHPlanetCharacter>(GetOwner())->GetController();
        const auto* Bag = Controller ? Controller->FindComponentByClass<UGHInventoryComponent>() : nullptr;
        if (!Bag || !Bag->GetSnapshot().Layout.Has(GH::Pack::HandEntry(Item))) return false;
        if (Item == EGHHeldItem::Bow && GetOwner()->HasAuthority()) Bow.bHasArrow = Bag->ArrowCount() > 0;
    }
    // 角色换装和控制器的按压分属两个通道，不能依赖取消请求先到。
    auto& Moves = CastChecked<AGHPlanetCharacter>(GetOwner())->Actions();
    if (GetOwner()->HasAuthority())
    {
        const auto& Frame = Moves.AuthorityFrame();
        if (Frame.PressId || Frame.QueuedId) Moves.CancelPress(Frame.PressId ? Frame.PressId : Frame.QueuedId);
    }
    else Moves.CancelLocalMelee();
    StopUse();
    State.Item = Item;
    if (GetOwner()->HasAuthority()) GetOwner()->ForceNetUpdate();
    else Changed.ExecuteIfBound(*CastChecked<AGHPlanetCharacter>(GetOwner()));
    return true;
}

void UGHEquipmentComponent::Practice(FVector Target)
{
    const auto& Pawn = *CastChecked<AGHPlanetCharacter>(GetOwner());
    if (!Pawn.IsLocallyControlled() || Target.ContainsNaN() ||
        State.Item != EGHHeldItem::Sword) return;
    const double Previous = LocalStart;
    StartUse(Target);
    if (Previous != LocalStart) ServerPractice(State.Item,Target);
}

void UGHEquipmentComponent::ServerPractice_Implementation(EGHHeldItem Item, FVector_NetQuantize Target)
{
    const auto& Pawn = *CastChecked<AGHPlanetCharacter>(GetOwner());
    if (Item != State.Item || Item != EGHHeldItem::Sword ||
        Pawn.Health() <= 0 || Pawn.Mount().IsMounted() || Pawn.GetTraversal() != EGHTraversal::None ||
        FVector::DistSquared(Pawn.GetActorLocation(),Target) > FMath::Square(6000.)) return;
    StartUse(Target);
}

void UGHEquipmentComponent::StartUse(FVector Target)
{
    const auto* Pawn = CastChecked<AGHPlanetCharacter>(GetOwner());
    if (State.Item == EGHHeldItem::Empty || !Pawn->Actions().Allows(EGHMotion::Tool) || Target.ContainsNaN()) return;
    const double Now = GetWorld()->GetTimeSeconds();
    const double Duration = UseDuration(State.Item);
    if (Duration <= 0.) return;
    const double Phase = LocalStart < 0. ? 1. : (Now-LocalStart)/Duration;
    // 连点时先完成当前挥动，避免一直卡在起手。连射可从举枪姿势直接接后坐。
    const bool bGun = State.Item == EGHHeldItem::BlockGun;
    if (Phase < (bGun ? .49 : .90)) return;
    ActiveCue.Gesture = EGHWorkGesture::None;
    State.Target = Target;
    LocalStart = bGun && Phase < .75 ? Now-.21*Duration : Now;
    State.Started = float(LocalStart);
    if (GetOwner()->HasAuthority()) State.GestureBarrier = GestureSerial;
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

void UGHEquipmentComponent::ShowGesture(EGHWorkGesture Gesture, FVector Target)
{
    if (GetNetMode() != NM_DedicatedServer || GestureSerial == MAX_int32) return;
    FGHWorkCue Cue;
    Cue.Gesture = Gesture;
    Cue.Life = CastChecked<AGHPlanetCharacter>(GetOwner())->Actions().Life();
    Cue.Id = ++GestureSerial;
    Cue.Started = GetWorld()->GetTimeSeconds();
    Cue.Target = Target;
    ReceiveGesture(Cue);
}

void UGHEquipmentComponent::ReceiveGesture_Implementation(FGHWorkCue Cue)
{
    if (GetNetMode() != NM_Client) return;
    const auto& Actions = CastChecked<AGHPlanetCharacter>(GetOwner())->Actions();
    if (!Cue.IsNew(Actions.Life(), GestureSerial)) return;
    // 即便手势被遮住、节流或已经结束，旧序号也不能再覆盖它。
    GestureSerial = Cue.Id;
    const auto* Game = GetWorld()->GetGameState();
    if (!Game || !Actions.Allows(EGHMotion::Interact)) return;
    if (Cue.Life == ActiveCue.Life && Cue.Gesture == ActiveCue.Gesture && Cue.Started - ActiveCue.Started < .40)
        return;

    const auto Id = Cue.Gesture == EGHWorkGesture::Operate ? EGHParam::AnimOperateMs :
        Cue.Gesture == EGHWorkGesture::Place ? EGHParam::AnimPlaceMs : EGHParam::AnimPickupMs;
    const float Duration = float(GH::Debug::Read(GetWorld(), Id) / 1000.);
    const double Age = FMath::Max(0., Game->GetServerWorldTimeSeconds() - Cue.Started);
    if (Age >= Duration) return;
    ActiveCue = Cue;
    GestureLength = Duration;
    GestureStart = GetWorld()->GetTimeSeconds() - Age;
}

EGHWorkGesture UGHEquipmentComponent::GetGesture(float& Age) const
{
    Age = float(GetWorld()->GetTimeSeconds() - GestureStart);
    if (Age < 0.f || Age >= GestureLength ||
        ActiveCue.Life != CastChecked<AGHPlanetCharacter>(GetOwner())->Actions().Life())
        return EGHWorkGesture::None;
    return ActiveCue.Gesture;
}

void UGHEquipmentComponent::StopUse()
{
    CancelBow();
    ReleasedAt = -1.;
    ActiveCue.Gesture = EGHWorkGesture::None;
    LocalStart = -1.;
    State.Started = -1.f;
    if (GetOwner()->HasAuthority()) State.GestureBarrier = GestureSerial;
}

void UGHEquipmentComponent::OnRep_State(const FGHHandState& Previous)
{
    if (State.Item != Previous.Item)
        Changed.ExecuteIfBound(*CastChecked<AGHPlanetCharacter>(GetOwner()));
    // RPC 与属性可乱序。旧状态不得清掉之后才开始的手势，迟到的旧手势也不能复活。
    GestureSerial = FMath::Max(GestureSerial,State.GestureBarrier);
    if (ActiveCue.Id <= State.GestureBarrier) ActiveCue.Gesture = EGHWorkGesture::None;
    // 只在收到动作时校时。随后使用客户端单调时间，避免时钟修正导致骨骼倒放。
    const auto* Game = GetWorld()->GetGameState();
    const double Age = Game ? FMath::Max(0.,Game->GetServerWorldTimeSeconds() - double(State.Started)) : 0.;
    LocalStart = State.Started < 0.f ? -1. : GetWorld()->GetTimeSeconds() - Age;
}

bool UGHEquipmentComponent::GetUse(float& Phase, FVector& Target) const
{
    if (State.Item == EGHHeldItem::Bow)
    {
        if (ReleasedAt < 0. || DrawingBow()) return false;
        Phase = float((FPlatformTime::Seconds()-ReleasedAt)*1000. / GH::Debug::Read(GetWorld(),EGHParam::BowRecoveryMs));
        Target = BowOrigin() + Bow.Direction*100.;
        return Phase >= 0 && Phase < 1.f;
    }
    if (LocalStart < 0.) return false;
    const double Elapsed = GetWorld()->GetTimeSeconds() - LocalStart;
    const float Duration = UseDuration(State.Item);
    if (Elapsed < 0. || Elapsed >= Duration) return false;
    Phase = float(Elapsed / Duration);
    Target = State.Target;
    return true;
}
