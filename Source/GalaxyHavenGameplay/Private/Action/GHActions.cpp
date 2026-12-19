#include "Action/GHActions.h"
#include "Combat/GHTrainingBeast.h"
#include "Engine/World.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Journey/GHJourney.h"
#include "Net/UnrealNetwork.h"
#include "Planet/GHPlanetCharacter.h"
#include "Planet/GHPlanetMovement.h"
#include <gametools/action/action.hpp>

namespace GH::Actions
{
    using namespace gametools::action;
    using M = EGHMotion;
    constexpr Mask Fallen = 1, Riding = 2, Traversing = 4;
    constexpr Mask Evade = 1, Follow = 2, Release = 4;
    constexpr int64 ChargeLimit = 3500;
    constexpr int64 FullChargeMs = 1200;
    constexpr int64 BufferMs = 220;

    // 全身、交互、装备三组。基础移动仍交给移动组件，只有全身动作能开打断窗口。
    static Spec Rule(M Move)
    {
        const uint32 Id = uint32(Move);
        constexpr Mask Stop = Fallen | Riding | Traversing;
        switch (Move)
        {
        case M::Strike: return {Id,0,10,450,0,Stop,0,Follow};
        case M::Charge: return {Id,0,15,ChargeLimit,0,Stop};
        case M::Heavy: return {Id,0,20,650,0,Stop,0,Release};
        case M::Dash: return {Id,0,30,250,0,Stop,0,Evade};
        case M::Roll: case M::Slide: return {Id,0,40,1,0,Stop,0,Evade};
        case M::Mount: return {Id,0,1,1,0,Stop};
        case M::Dismount: return {Id,0,1,1,Riding,Fallen | Traversing};
        case M::Jump: return {Id,0,1,1,0,Stop};
        case M::Tool: case M::Interact: return {Id,1,1,1,0,Stop};
        case M::Equip: return {Id,2,1,1,0,Stop};
        default: return {};
        }
    }

    static Decision Check(const AGHPlanetCharacter& Pawn, const FGHActionFrame& Frame,
                          int64 Now, M Request, bool bBuffer)
    {
        auto Spec = Rule(Request);
        Mask Tags = Pawn.Health() <= 0 ? Fallen : 0;
        if (Pawn.Mount().IsMounted()) Tags |= Riding;
        if (Pawn.GetTraversal() != EGHTraversal::None) Tags |= Traversing;
        // 瞬时操作只做查询，不为装备或工具制造第二个计时器。
        Slot Slots[3]{};
        Slots[0].excludes = 6;
        Slots[1].excludes = Slots[2].excludes = 1;
        Window Windows[2]{};
        if (Frame.Motion != M::Idle)
        {
            const auto Old = Rule(Frame.Motion);
            const int64 Elapsed = FMath::Max<int64>(Now - Frame.StartedMs, 0);
            if (Elapsed < Old.duration_ms)
            {
                Slots[0].active = {Old.id, 1, Old.priority, Old.duration_ms, Elapsed};
                if (Frame.Motion == M::Strike)
                {
                    Windows[0] = {180,450,Evade};
                    if (Frame.Combo < 3 && Request == M::Strike)
                    {
                        Windows[1] = {300,450,Follow};
                        ++Spec.priority;
                    }
                }
                else if (Frame.Motion == M::Heavy) Windows[0] = {360,650,Evade};
                else if (Frame.Motion == M::Charge) Windows[0] = {0,ChargeLimit,Evade | Release};
            }
        }
        if (Request == M::Heavy && Slots[0].active.id != uint32(M::Charge)) return {Status::MissingTags};
        return decide(Slots,Spec,Tags,Windows,bBuffer ? BufferMode::OnConflict : BufferMode::Never);
    }

    static uint8 NextCombo(const FGHActionFrame& Frame, int64 Time)
    {
        const int64 Age = Time - Frame.StartedMs;
        if (Frame.Motion == M::Strike && Frame.Combo < 3 && Age >= 300 && Age < 580)
            return Frame.Combo + 1;
        return 1;
    }

    static UGHJourney* Journal(AGHPlanetCharacter& Pawn)
    {
        auto* Controller = Pawn.GetController();
        return Controller ? Controller->FindComponentByClass<UGHJourney>() : nullptr;
    }

    static int32 Target(const UGHJourney& Session)
    {
        const auto* Camp = Session.State().Camp.Get();
        return IsValid(Camp) && IsValid(Camp->Beast) ? Camp->Beast->Encounter() : 0;
    }
}

UGHActions::UGHActions()
{
    SetIsReplicatedByDefault(true);
    PrimaryComponentTick.bCanEverTick = true;
    PrimaryComponentTick.bStartWithTickEnabled = false;
}

void UGHActions::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME(UGHActions, Authoritative);
}

int64 UGHActions::Now() const
{
    const auto* Game = GetWorld()->GetGameState();
    return FMath::Max<int64>(0, FMath::FloorToInt64(1000. * (Game ?
        Game->GetServerWorldTimeSeconds() : GetWorld()->GetTimeSeconds())));
}

const FGHActionFrame& UGHActions::Visible() const
{
    if (PredictionId) return Predicted;
    return Confirmed.Serial > Authoritative.Serial ? Confirmed : Authoritative;
}

EGHMotion UGHActions::Current(float* Phase) const
{
    const auto& State = Visible();
    const int64 Age = FMath::Max<int64>(0, Now() - State.StartedMs);
    const int64 Length = GH::Actions::Rule(State.Motion).duration_ms;
    if (Phase) *Phase = Age < Length ? float(Age) / float(Length) : 0.f;
    return Age < Length ? State.Motion : EGHMotion::Idle;
}

uint8 UGHActions::Combo() const
{
    return Current() == EGHMotion::Strike ? Visible().Combo : 0;
}

bool UGHActions::Allows(EGHMotion Move) const
{
    if (Visible().Serial == MAX_int32) return false;
    return GH::Actions::Check(*CastChecked<AGHPlanetCharacter>(GetOwner()),Visible(),Now(),Move,false).accepted();
}

int32 UGHActions::ChargePercent() const
{
    if (Current() != EGHMotion::Charge) return 0;
    const int64 Age = FMath::Clamp<int64>(Now() - Visible().StartedMs, 0, GH::Actions::FullChargeMs);
    return int32(100 * Age / GH::Actions::FullChargeMs);
}

int32 UGHActions::Power(bool bHeavy) const
{
    if (!bHeavy)
    {
        constexpr int32 Damage[]{0,20,25,35};
        return Damage[GH::Actions::NextCombo(Visible(),Now())];
    }
    // 蓄力时长只取服务器起始时间。松键只表达释放意图。
    return 30 + int32(FMath::Clamp<int64>(Now() - Visible().StartedMs, 0, GH::Actions::FullChargeMs) / 40);
}

FGHActionFrame UGHActions::Next(EGHMotion Move) const
{
    FGHActionFrame Frame;
    Frame.Motion = Move;
    Frame.StartedMs = Now();
    const auto& Before = Visible();
    Frame.Serial = Before.Serial == MAX_int32 ? MAX_int32 : Before.Serial + 1;
    if (Move == EGHMotion::Strike) Frame.Combo = GH::Actions::NextCombo(Before,Frame.StartedMs);
    return Frame;
}

void UGHActions::Commit(EGHMotion Move)
{
    auto* Pawn = CastChecked<AGHPlanetCharacter>(GetOwner());
    if (!Pawn->HasAuthority()) return;
    ChargeId = ChargeEncounter = 0;
    Authoritative = Next(Move);
    Pawn->Hands().StopUse();
    Pawn->ForceNetUpdate();
}

bool UGHActions::BeginCharge(int32 Id, int32 Encounter)
{
    if (!GetOwner()->HasAuthority() || Id <= 0 || Encounter <= 0 || !Allows(EGHMotion::Charge)) return false;
    Commit(EGHMotion::Charge);
    ChargeId = Id;
    ChargeEncounter = Encounter;
    return true;
}

bool UGHActions::IsCharge(int32 Id, int32 Encounter) const
{
    return Id && Id == ChargeId && ChargeEncounter == Encounter && Current() == EGHMotion::Charge;
}

void UGHActions::OnRep_Action()
{
    if (Current() != EGHMotion::Idle) CastChecked<AGHPlanetCharacter>(GetOwner())->Hands().StopUse();
}

void UGHActions::Predict(EGHAction Command, int32 Request)
{
    using A = EGHAction;
    using M = EGHMotion;
    M Move;
    switch (Command)
    {
    case A::Attack: Move = M::Strike; break;
    case A::Dash: Move = M::Dash; break;
    case A::Charge: Move = M::Charge; break;
    case A::ReleaseCharge: Move = M::Heavy; break;
    case A::CancelCharge: Move = M::Idle; break;
    default: return;
    }
    if (Move != M::Idle && !Allows(Move)) return;
    Predicted = Next(Move);
    PredictionId = Request;
}

void UGHActions::Resolve(int32 Request, const FGHActionFrame& Frame)
{
    // 回执和角色属性分属不同通道。旧回执不能覆盖更晚的预测或服务器帧。
    if (Frame.Serial > Confirmed.Serial) Confirmed = Frame;
    if (PredictionId == Request) PredictionId = 0;
}

void UGHActions::ClearBuffer()
{
    Buffered = EGHMotion::Idle;
    Expires = BufferedTarget = 0;
    SetComponentTickEnabled(false);
}

void UGHActions::Clear()
{
    ClearBuffer();
    PredictionId = 0;
    if (GetOwner()->HasAuthority() && Authoritative.Motion != EGHMotion::Idle) Commit(EGHMotion::Idle);
}

void UGHActions::Dispatch(EGHMotion Move)
{
    auto* Pawn = CastChecked<AGHPlanetCharacter>(GetOwner());
    if (Move == EGHMotion::Roll) Pawn->RequestRoll(true);
    else if (auto* Session = GH::Actions::Journal(*Pawn))
        Session->Send(Move == EGHMotion::Strike ? EGHAction::Attack : EGHAction::Dash);
}

void UGHActions::Input(EGHMotion Move)
{
    using namespace GH::Actions;
    auto* Pawn = CastChecked<AGHPlanetCharacter>(GetOwner());
    if (GetNetMode() != NM_Client || !Pawn->IsLocallyControlled() ||
        (Move != M::Strike && Move != M::Dash && Move != M::Roll)) return;
    const int64 Time = Now();
    const auto Result = Check(*Pawn,Visible(),Time,Move,true);
    if (Result.accepted())
    {
        ClearBuffer();
        Dispatch(Move);
        return;
    }
    if (Result.status != Status::Buffered || Current() == M::Charge) return;
    const int64 Local = FMath::FloorToInt64(GetWorld()->GetTimeSeconds()*1000.);
    const auto Spec = Rule(Move);
    Slot SlotData[1]{};
    if (HasBuffer()) SlotData[0].pending = {uint32(Buffered), Rule(Buffered).priority, Expires};
    const auto* Session = Journal(*Pawn);
    if (!Session) return;
    if (offer(SlotData,0,{Spec.id, Spec.priority, Local + BufferMs},Local) != Status::Success) return;
    Buffered = Move;
    BufferedTarget = Target(*Session);
    Expires = SlotData[0].pending.expires_ms;
    SetComponentTickEnabled(true);
}

void UGHActions::TickComponent(float Delta, ELevelTick Type, FActorComponentTickFunction* Tick)
{
    Super::TickComponent(Delta,Type,Tick);
    using namespace GH::Actions;
    auto& Pawn = *CastChecked<AGHPlanetCharacter>(GetOwner());
    auto* Session = Journal(Pawn);
    const int64 Local = FMath::FloorToInt64(GetWorld()->GetTimeSeconds()*1000.);
    Slot SlotData[1]{};
    SlotData[0].pending = {uint32(Buffered), Rule(Buffered).priority, Expires};
    if (!Session || !Pawn.IsLocallyControlled() || peek(SlotData,0,Local).status != Status::Success ||
        (Buffered == M::Strike && Target(*Session) != BufferedTarget))
    {
        ClearBuffer();
        return;
    }
    if (PredictionId || !Allows(Buffered)) return;
    const auto Intent = Buffered;
    ClearBuffer();
    Dispatch(Intent);
}

bool AGHPlanetCharacter::CanStrike(int32 Power) const
{
    const bool bHeavy = Actions().Current() == EGHMotion::Charge;
    return Actions().Allows(bHeavy ? EGHMotion::Heavy : EGHMotion::Strike) && Power == Actions().Power(bHeavy);
}

void AGHPlanetCharacter::OnStrike(int32 Power)
{
    Actions().Commit(Actions().Current() == EGHMotion::Charge ? EGHMotion::Heavy : EGHMotion::Strike);
}

void AGHPlanetCharacter::CancelActions()
{
    Actions().Clear();
    Mount().ForceDismount();
    Hands().StopUse();
    auto* Movement = CastChecked<UGHPlanetMovement>(GetCharacterMovement());
    Movement->Step = {};
    Movement->bRoll = false;
    Traversal = EGHTraversal::None;
}
