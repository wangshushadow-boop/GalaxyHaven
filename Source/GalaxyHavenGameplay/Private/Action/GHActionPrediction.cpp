#include "Action/GHActions.h"
#include "Action/GHActionRules.h"
#include "Abilities/GHSkillCatalog.h"
#include "Debug/GHDebug.h"
#include "Engine/World.h"
#include "GameFramework/Controller.h"
#include "Journey/GHJourney.h"
#include "Planet/GHPlanetCharacter.h"

static UGHJourney* FindActionCommands(AGHPlanetCharacter& Pawn)
{
    auto* Controller = Pawn.GetController();
    return Controller ? Controller->FindComponentByClass<UGHJourney>() : nullptr;
}

void UGHActions::OnRep_Action()
{
    if (Current() != EGHMotion::Idle) CastChecked<AGHPlanetCharacter>(GetOwner())->Hands().StopUse();
}

void UGHActions::Predict(EGHAction Command, int32 Request, int32 PressId, int32 SkillId)
{
    using A = EGHAction;
    using M = EGHMotion;
    using namespace GH::Actions;
    const auto Frame = Visible();
    // 旧松手/取消仍交给专服拒绝，不能提前抹掉新的本地按压。
    if (Command == A::ReleaseCharge && Frame.PressId != PressId) return;
    if (Command == A::CancelCharge && (!PressId || PendingPress(Frame) != PressId)) return;
    const int64 Time = Now();
    switch (Command)
    {
    case A::Charge:
        // 松防已在按压之前发出。旧举剑帧可能还在路上，预测只清除持剑防御，保留上一刀。
        Predicted = SwordGuard(Frame) ? Next(M::Idle) : Frame;
        Predicted.bGuardQueued = false;
        if (!CapturePress(Predicted, *CastChecked<AGHPlanetCharacter>(GetOwner()), Request, Time)) return;
        break;
    case A::ReleaseCharge:
    {
        if (!Frame.PressId) return;
        const FMeleeRelease Shot{Frame, PressRules, Time};
        UE_LOG(LogGHMelee, Verbose, TEXT("Melee client id=%d ms=%lld stage=%d"),
            Frame.PressId, Shot.HeldMs, int32(Shot.Tier));
        if (Shot.YieldsToQueue())
        {
            Predicted = Frame;
            DropPress(Predicted);
            break;
        }
        const auto Plan = PlanMelee(Shot, true);
        if (Plan == EMeleePlan::Start) Predicted = NextMelee(Shot);
        else if (Plan == EMeleePlan::Queue) Predicted = Shot.Queue();
        else
        {
            Predicted = Frame;
            DropInputs(Predicted);
        }
        break;
    }
    case A::CancelCharge:
        Predicted = Frame;
        DropInputs(Predicted);
        break;
    case A::Dash:
    {
        if (!Allows(M::Dash)) return;
        // 正在蓄力时保留原按压直到疾步获准，避免拒绝回执前松键或失焦丢失编号。
        if (Frame.PressId) return;
        const auto* Skill = GH::Skills::Resolve(GetWorld(), SkillId);
        if (!Skill || !Skill->Supports(EGHAction::Dash)) return;
        Predicted = Next(M::Dash,Skill);
        break;
    }
    default: return;
    }
    PredictionId = Request;
}

void UGHActions::OnRep_Life()
{
    ResetPrediction();
    auto* Pawn = CastChecked<AGHPlanetCharacter>(GetOwner());
    if (Pawn->GetLocalRole() == ROLE_AutonomousProxy) Pawn->ResetLife();
}

void UGHActions::ResetPrediction()
{
    // 旧控制期或旧生命的回执会被丢弃，切换时主动清空本地预测。
    Clear();
    Confirmed = {};
}

void UGHActions::Resolve(int32 Request, const FGHActionFrame& Frame)
{
    // 回执和角色属性分属不同通道。旧回执不能覆盖更晚的预测或服务器帧。
    if (Frame.Serial > Confirmed.Serial) Confirmed = Frame;
    if (PredictionId == Request)
    {
        UE_LOG(LogGHMelee, Verbose, TEXT("resolve request=%d predicted=%d/%d server=%d/%d origin=%d queued=%d"),
            Request, int32(Predicted.Motion), Predicted.Combo, int32(Frame.Motion), Frame.Combo,
            Frame.OriginPress, Frame.QueuedId);
        PredictionId = 0;
    }
}

void UGHActions::CancelLocalMelee()
{
    auto& Pawn = *CastChecked<AGHPlanetCharacter>(GetOwner());
    if (GetNetMode() != NM_Client || !Pawn.IsLocallyControlled()) return;
    const int32 Id = GH::Actions::PendingPress(Visible());
    if (!Id) return;
    if (auto* Commands = FindActionCommands(Pawn)) Commands->Send(EGHAction::CancelCharge, Id);
}

void UGHActions::ClearBuffer()
{
    Buffered = {};
    RefreshTickEnabled();
}

void UGHActions::Dispatch(EGHMotion Move, int32 SkillId)
{
    auto* Pawn = CastChecked<AGHPlanetCharacter>(GetOwner());
    if (Move == EGHMotion::Roll) Pawn->RequestRoll(true);
    else if (auto* Commands = FindActionCommands(*Pawn))
        Commands->SendDefinition(EGHAction::Dash, SkillId);
}

void UGHActions::Input(EGHMotion Move, int32 SkillId)
{
    using M = EGHMotion;
    using namespace gametools::action;
    auto* Pawn = CastChecked<AGHPlanetCharacter>(GetOwner());
    if (GetNetMode() != NM_Client || !Pawn->IsLocallyControlled() ||
        (Move != M::Dash && Move != M::Roll)) return;
    const int64 Time = Now();
    const auto Result = GH::Actions::Check(*Pawn,Visible(),Time,Move,true);
    // 移动组件只消费一次翻滚请求。冷却未结束时，沿用闪避缓存等到可起步。
    const float Cooldown = Move == M::Roll ? Pawn->RollCooldown() : 0.f;
    if (Result.accepted() && Cooldown <= 0.f)
    {
        ClearBuffer();
        Dispatch(Move, SkillId);
        return;
    }
    if ((!Result.accepted() && Result.status != Status::Buffered) || Current() == M::Charge) return;
    const int64 WindowMs = int64(GH::Debug::Read(GetWorld(), EGHParam::BufferMs));
    if (Cooldown * 1000.f >= WindowMs) return;
    const int64 Local = FMath::FloorToInt64(GetWorld()->GetTimeSeconds()*1000.);
    const auto PriorityId = Move == M::Roll ? EGHParam::EvadePriority : EGHParam::DashPriority;
    const int32 Priority = int32(GH::Debug::Read(GetWorld(), PriorityId));
    Slot Slots[1]{};
    Slots[0].pending = {uint32(Buffered.Move), Buffered.Priority, Buffered.ExpiresMs};
    if (!FindActionCommands(*Pawn)) return;
    if (offer(Slots, 0, {uint32(Move), Priority, Local + WindowMs}, Local) != Status::Success) return;
    Buffered = {Move, Priority, Slots[0].pending.expires_ms, SkillId};
    RefreshTickEnabled();
}

void UGHActions::TickBuffer()
{
    using namespace gametools::action;
    auto& Pawn = *CastChecked<AGHPlanetCharacter>(GetOwner());
    auto* Commands = FindActionCommands(Pawn);
    const int64 Local = FMath::FloorToInt64(GetWorld()->GetTimeSeconds()*1000.);
    Slot Slots[1]{};
    Slots[0].pending = {uint32(Buffered.Move), Buffered.Priority, Buffered.ExpiresMs};
    if (!Commands || !Pawn.IsLocallyControlled() || peek(Slots, 0, Local).status != Status::Success)
    {
        ClearBuffer();
        return;
    }
    if (Buffered.Move == EGHMotion::Roll && Pawn.RollCooldown() > 0.f) return;
    if (PredictionId || !Allows(Buffered.Move)) return;
    const auto Intent = Buffered;
    ClearBuffer();
    Dispatch(Intent.Move, Intent.SkillId);
}
