#include "Action/GHActions.h"
#include "Planet/GHPlanetCatalog.h"
#include "Action/GHActionRules.h"
#include "Abilities/GHAbilities.h"
#include "Combat/GHCombatTarget.h"
#include "GameFramework/Controller.h"
#include "Players/GHPlayerSession.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Planet/GHPlanetCharacter.h"

void UGHActions::Publish(const FGHActionFrame& Frame)
{
    auto& Pawn = *CastChecked<AGHPlanetCharacter>(GetOwner());
    const int32 Serial = Authoritative.Serial;
    // 打断只停止剩余位移，已提交的消耗和冷却仍归 GAS 管理。
    if (Authoritative.Motion == EGHMotion::Dash && Frame.Motion != EGHMotion::Dash)
        Pawn.GetCharacterMovement()->RemoveRootMotionSource(GH::Skills::DashRootMotion);
    Authoritative = Frame;
    if (Serial < MAX_int32) Authoritative.Serial = Serial + 1;
    if (Swing.Serial) Swing = {};
    RefreshTickEnabled();
    Pawn.ForceNetUpdate();
}

void UGHActions::SetSwordGuard(bool bRaised, int32 ExpectedLife)
{
    if (!GetOwner()->HasAuthority() || ExpectedLife != LifeId) return;
    if (!bRaised)
    {
        CancelQueuedGuard();
        if (GH::Actions::SwordGuard(Authoritative)) Commit(EGHMotion::Idle);
        return;
    }
    const auto& Pawn = *CastChecked<AGHPlanetCharacter>(GetOwner());
    if (Authoritative.bGuardQueued || !Pawn.IsCombatant() || Pawn.Health() <= 0 ||
        Pawn.HeldItem() != EGHHeldItem::Sword || Pawn.Mount().IsMounted() ||
        Pawn.GetTraversal() != EGHTraversal::None) return;

    // 挥剑判定结束后仍要等本刀完整收招才能格挡。
    if (Authoritative.bSword && (Authoritative.Motion == EGHMotion::Strike || Authoritative.Motion == EGHMotion::Heavy) &&
        (Active.Instance || Now() - Authoritative.StartedMs < Authoritative.DurationMs))
    {
        if (Authoritative.WeaponEntry != Pawn.Hands().HeldEntry()) return;
        auto Frame = Authoritative;
        // 防御优先于尚未出手的下一刀，不改变本刀的实例、命中窗口或朝向。
        GH::Actions::DropInputs(Frame);
        Frame.bGuardQueued = true;
        Publish(Frame);
        return;
    }
    RaiseSwordGuard();
}

void UGHActions::CancelQueuedGuard()
{
    if (!Authoritative.bGuardQueued) return;
    auto Frame = Authoritative;
    Frame.bGuardQueued = false;
    Publish(Frame);
}

void UGHActions::RaiseSwordGuard()
{
    auto& Pawn = *CastChecked<AGHPlanetCharacter>(GetOwner());
    if (!Pawn.IsCombatant() || Pawn.HeldItem() != EGHHeldItem::Sword || Active.Instance ||
        GH::Actions::PendingPress(Authoritative) || !Allows(EGHMotion::Guard)) return;

    const auto Rules = FGHGuardRules::Read(GetWorld());
    if (!Rules.Valid()) return;
    Guard = Rules;
    auto Frame = Next(EGHMotion::Guard);
    // 持续格挡由松键、破防、闪避或换装结束。连续点按不能反复刷新招架窗口。
    Frame.bSword = true;
    Frame.WeaponEntry = Pawn.Hands().HeldEntry();
    Frame.DurationMs = MAX_int32;
    Frame.ParryMs = Frame.StartedMs >= NextSwordParryMs ? Guard.ParryMs : 0;
    NextSwordParryMs = Frame.StartedMs + Guard.DurationMs;
    Publish(Frame);
    Pawn.Hands().StopUse();
}

void UGHActions::Commit(EGHMotion Move, const FGHSkillDefinition* Skill)
{
    auto* Pawn = CastChecked<AGHPlanetCharacter>(GetOwner());
    if (!Pawn->HasAuthority() || (Move == EGHMotion::Dash && !Skill)) return;
    // 普通出手统一经 TryStartMelee，玩家按压和 AI 决策分别校验来源与目标。
    if (Move == EGHMotion::Strike || Move == EGHMotion::Heavy) return;
    if (Move == EGHMotion::Dash && Swing.Serial) AdvanceSwing();
    if (Move == EGHMotion::Idle) CancelMelee(EGHMissReason::Interrupted);
    else if (Active.Instance) AdvanceMelee(Now(), true);
    if (Move == EGHMotion::Charge) PressRules = GH::Actions::ReadPress(*Pawn);
    Publish(Next(Move,Skill));
    Pawn->Hands().StopUse();
}

bool UGHActions::TryAIStrike(AActor& Target)
{
    auto& Pawn = *CastChecked<AGHPlanetCharacter>(GetOwner());
    if (!Pawn.IsCombatAI() || Pawn.Ranged().DrawingBow() || Authoritative.bGuardQueued ||
        GH::Planet::Protected(*GetWorld(), Pawn.GetActorLocation())) return false;
    const auto* Receiver = GH::Combat::Eligible(&Target, Pawn);
    if (!Receiver || !Receiver->CanReach(Pawn)) return false;

    // AI 直接决定轻击，不创建玩家按压、输入缓存或预测回执。
    const auto Rules = GH::Actions::ReadPress(Pawn);
    const FMeleeRelease Shot{Authoritative, Rules, Now(), 0};
    return PlanMelee(Shot) == EMeleePlan::Start && TryStartMelee(&Target, Shot);
}

bool UGHActions::Press(int32 Id, AActor* Target)
{
    using namespace GH::Actions;
    using M = EGHMotion;
    const auto& Pawn = *CastChecked<AGHPlanetCharacter>(GetOwner());
    const auto* Receiver = GH::Combat::Eligible(Target, Pawn);
    if (!Pawn.HasAuthority() || !Pawn.IsPlayerControlled() || Id <= 0 || (Target && !Receiver) || HeldMs() >= 0 ||
        !GH::Planet::CanMelee(Pawn.HeldItem()) || Authoritative.Serial == MAX_int32) return false;
    const int64 Time = Now();
    // 练习动作结算和持剑等待格挡期间都不接受下一次攻击按压。
    if (Swing.Serial || Authoritative.bGuardQueued || (Authoritative.Motion == M::Guard && Current() == M::Guard))
        return false;
    const auto Result = Check(Pawn, Authoritative, Time, M::Charge, true);
    if (!Result.accepted() && Result.status != gametools::action::Status::Buffered) return false;
    auto Frame = Authoritative;
    if (!CapturePress(Frame, Pawn, Id, Time)) return false;
    PressTarget = Target;
    PressEncounter = GH::Combat::Generation(Target);
    Publish(Frame);
    return true;
}

bool UGHActions::CancelPress(int32 Id)
{
    if (!GetOwner()->HasAuthority() || Id <= 0) return false;
    auto Frame = Authoritative;
    if (Frame.PressId == Id) GH::Actions::DropPress(Frame);
    else if (Frame.QueuedId != Id) return false;
    GH::Actions::DropQueue(Frame);
    UE_LOG(LogGHMelee, Verbose, TEXT("Melee cancel id=%d ms=%lld"), Id,
        Authoritative.PressId == Id ? Now() - Authoritative.PressedMs : 0LL);
    Publish(Frame);
    return true;
}

bool UGHActions::Release(int32 Id, int32 Encounter, AActor* Target)
{
    using namespace GH::Actions;
    if (!GetOwner()->HasAuthority() || Id <= 0 || Authoritative.PressId != Id) return false;
    auto& Pawn = *CastChecked<AGHPlanetCharacter>(GetOwner());
    const int64 Time = Now();
    if (Active.Instance) AdvanceMelee(Time);
    if (Authoritative.PressId != Id) return false;
    const FMeleeRelease Shot{Authoritative, PressRules, Time};
    UE_LOG(LogGHMelee, Verbose, TEXT("Melee server id=%d ms=%lld stage=%d"), Id, Shot.HeldMs, int32(Shot.Tier));
    const auto* Receiver = GH::Combat::Eligible(Target, Pawn);
    if (PressTarget.Get() == Target && Encounter == PressEncounter &&
        PressRules.Life == LifeId && PressRules.Melee.Shape.Matches(Pawn) &&
        (Target ? Receiver && Receiver->Encounter() == Encounter && Receiver->CanReach(Pawn) : Encounter == 0))
    {
        if (Shot.YieldsToQueue())
        {
            // 可靠请求可能先于本帧的组件更新。避免新轻点抢占同一个窗口。
            const int32 First = Authoritative.QueuedId;
            AdvanceMeleeInputs(Time);
            if (Authoritative.PressId != Id) return false;
            if (Authoritative.OriginPress == First || Authoritative.QueuedId == First)
            {
                auto Frame = Authoritative;
                DropPress(Frame);
                Publish(Frame);
                return true;
            }
        }
        const auto Plan = PlanMelee(Shot);
        if (Plan == EMeleePlan::Start && TryStartMelee(Target, Shot)) return true;
        if (Plan == EMeleePlan::Queue)
        {
            const auto Frame = Shot.Queue();
            Queued = {Shot.Rules, Shot.Before.PressedMs, Shot.HeldMs, Shot.Plan.ready_ms, Encounter, Target};
            Publish(Frame);
            return true;
        }
    }
    CancelPress(Id);
    return false;
}

// 先推进已出手攻击。到期先于执行，排队时间不参与蓄力。
void UGHActions::TickMelee()
{
    const int64 Time = Now();
    if (Active.Instance) AdvanceMelee(Time);
    AdvanceMeleeInputs(Time);
}

void UGHActions::AdvanceMeleeInputs(int64 Time)
{
    using namespace GH::Actions;
    auto& Pawn = *CastChecked<AGHPlanetCharacter>(GetOwner());
    const auto HasPlayer = [&Pawn]
    {
        const auto* Controller = Pawn.GetController();
        if (!IsValid(Controller) || !Pawn.IsPlayerControlled() || Controller->GetPawn() != &Pawn) return false;
        const auto* Session = Controller->FindComponentByClass<UGHPlayerSession>();
        return IsValid(Session) && Session->IsBound();
    };
    if (Authoritative.bGuardQueued)
    {
        // 先结算跨帧的最后一次接触，再在收招当帧按当前角色状态复核格挡。
        if (Time - Authoritative.StartedMs < Authoritative.DurationMs) return;
        if ((Pawn.IsCombatAI() || HasPlayer()) && Authoritative.WeaponEntry == Pawn.Hands().HeldEntry()) RaiseSwordGuard();
        CancelQueuedGuard();
        return;
    }
    if (!PendingPress(Authoritative)) return;
    // 到期出队的空手攻击会重新验距。先处理遮挡，再取动作和目标快照。
    if (Authoritative.QueuedId && Time >= Queued.ReadyMs && Queued.Target.IsValid() &&
        GH::Combat::PrepareSight(*GetWorld()) && (!IsValid(this) || !IsValid(&Pawn))) return;
    auto Frame = Authoritative;
    const bool Valid = HasPlayer() && Pawn.Health() > 0 && GH::Planet::CanMelee(Pawn.HeldItem()) &&
        !GH::Planet::Protected(*GetWorld(), Pawn.GetActorLocation()) && !Pawn.Mount().IsMounted() && Pawn.GetTraversal() == EGHTraversal::None;
    // 预输入与下一次按压可以指向不同目标，分别核对实体与代次。
    const auto Live = [&](AActor* Target, const FGHPressRules& Rules) -> int32
    {
        if (!Valid || Rules.Life != LifeId || !Rules.Melee.Shape.Matches(Pawn))
            return INDEX_NONE;
        if (!Target) return 0;
        const auto* Receiver = GH::Combat::Eligible(Target, Pawn);
        return Receiver ? Receiver->Encounter() : INDEX_NONE;
    };
    if (Frame.PressId)
    {
        const int32 Encounter = Live(PressTarget.Get(), PressRules);
        if (Encounter != PressEncounter)
        {
            UE_LOG(LogGHMelee, Verbose, TEXT("Melee stop id=%d ms=%lld encounter=%d"), Frame.PressId,
                Time - Frame.PressedMs, Encounter);
            DropPress(Frame);
        }
    }
    if (Frame.QueuedId)
    {
        auto* Target = Queued.Target.Get();
        if (Time >= Frame.ExpiresMs || Live(Target, Queued.Rules) != Queued.Encounter ||
            IsCharging(Frame, Time)) DropQueue(Frame);
        else if (Time >= Queued.ReadyMs && TryQueuedMelee(Pawn, Frame, Target, Time)) return;
    }
    if (Frame.PressId != Authoritative.PressId || Frame.QueuedId != Authoritative.QueuedId)
        Publish(Frame);
}

bool UGHActions::TryQueuedMelee(const AGHPlanetCharacter& Pawn, FGHActionFrame& Frame, AActor* Target, int64 Time)
{
    // 排队只能推迟出手，不能把上一刀之前的按压变成出手后的续招输入。
    auto Before = Frame;
    Before.PressId = Frame.QueuedId;
    Before.PressedMs = Queued.PressedMs;
    Before.Timing = Queued.Rules.Timing;
    const FMeleeRelease Shot{Before, Queued.Rules, Time, Queued.HeldMs};
    if (PlanMelee(Shot) != EMeleePlan::Start) return false;

    // 出招窗口开放后才验距离，已消费的松键不会等目标回到范围再补发。
    GH::Actions::DropQueue(Frame);
    const auto* Receiver = GH::Combat::Eligible(Target, Pawn);
    if ((Target && (!Receiver || !Receiver->CanReach(Pawn))) || !TryStartMelee(Target, Shot)) return false;

    // 等待接招期间可能再次按下。先发布已出手的一刀，再恢复新按压。
    if (Frame.PressId)
    {
        auto Started = Authoritative;
        Started.PressId = Frame.PressId;
        Started.PressedMs = Frame.PressedMs;
        Started.Timing = Frame.Timing;
        Publish(Started);
    }
    return true;
}

void UGHActions::OnHeldChange()
{
    if (!GetOwner()->HasAuthority())
    {
        CancelLocalMelee();
        return;
    }
    GH::Combat::ClearRiposte(*CastChecked<AGHPlanetCharacter>(GetOwner()));
    // 当场注销接触检测。即使同一帧内又切回原剑，旧攻击也不会恢复。
    CancelQueuedGuard();
    CancelMelee(EGHMissReason::Invalid);
    if (GH::Actions::SwordGuard(Authoritative))
        Commit(EGHMotion::Idle);
    else if (const int32 Id = GH::Actions::PendingPress(Authoritative))
        CancelPress(Id);
}
