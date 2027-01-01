#include "Planet/GHWildlife.h"
#include "Debug/GHDebug.h"
#include "Engine/World.h"
#include "GameFramework/PlayerState.h"
#include "Planet/GHPlanetCharacter.h"

namespace
{
    using Phase = EGHWildPhase;
    using GH::AI::EStep;
    using GH::AI::EWildOp;
    using GH::AI::FWildCostStep;
    using GH::AI::FWildCostTimer;
}

bool UGHWildlife::AdvanceAttack(FStepContext& Frame)
{
    auto& Beast = Frame.Beast;
    if (Beast.Phase() == Phase::Chase) return false;
    if (Frame.Now - Beast.PhaseStart < Beast.PhaseDuration) return true;
    if (Beast.Phase() == Phase::Recover)
    {
        Beast.SetPhase(Phase::Chase);
        return true;
    }

    // 预警锁定发起时的角色、控制和生命代次。补算毒伤或反击回调都可能换控或改写阶段。
    if (Beast.bResolvingBite) return true;
    const auto& Focus = Frame.Observation.Focus;
    auto* Target = Focus.Current();
    if (!Target || Beast.TargetIntent() != Focus) return true;
    const int32 Encounter = Beast.Encounter();
    const auto StillAttacking = [&]
    {
        return IsValid(&Beast) && Beast.Encounter() == Encounter && Beast.Phase() == Phase::Windup &&
            Beast.TargetIntent() == Focus && Focus.Current() == Target;
    };
    bool bVisible;
    {
        FWildCostTimer Sense(Cost, &FWildCostStep::Sense);
        bVisible = Beast.HasSight(*Target, Frame.LoseRange, Frame.Sight);
    }
    if (!StillAttacking()) return true;
    if (FVector::DistSquared(Frame.Here, Target->GetActorLocation()) > FMath::Square(Beast.AttackRange))
        TraceEvent(Beast, TEXT("Bite"), TEXT("OutOfRange"), TEXT("Miss"));
    else if (!bVisible)
        TraceEvent(Beast, TEXT("Bite"), TEXT("Occluded"), TEXT("Miss"));
    else
    {
        TGuardValue<bool> Resolving(Beast.bResolvingBite, true);
        if (!Beast.SettleEffects() || !StillAttacking()) return true;
        [[maybe_unused]] const auto Outcome = Target->ReceiveCounterattack(Beast, Beast.CounterInput());
        if (!StillAttacking()) return true;
#if !UE_BUILD_SHIPPING
        if (TraceNumber > 0 && Beast.GetNumber() == TraceNumber)
            TraceEvent(Beast, TEXT("Bite"), TEXT("Contact"),
                *StaticEnum<EGHDefenseOutcome>()->GetNameStringByValue(int64(Outcome)));
#endif
        UE_LOG(LogTemp, Display, TEXT("Wild bite id=%d generation=%d hp=%d"),
            Beast.GetNumber(), Encounter, Target->Health());
    }
    Beast.SetPhase(Phase::Recover);
    return true;
}

void UGHWildlife::OnWindupEnded(AGHWildBeast& Beast)
{
    if (Beast.Phase() == EGHWildPhase::Chase)
        TraceEvent(Beast, TEXT("Bite"), TEXT("Control"), TEXT("Interrupted"));
    else if (Beast.Phase() == EGHWildPhase::Down)
        TraceEvent(Beast, TEXT("Bite"), TEXT("Down"), TEXT("Interrupted"));
    auto* Walker = FindWalker(Beast);
    if (!Walker || !Walker->Permit) return;
    if (Pack.Release(*Walker->Permit))
        UE_LOG(LogTemp, Display, TEXT("PackHunt release member=%d serial=%llu"),
            Beast.GetNumber(), Walker->Permit->Serial);
    Walker->Permit.Reset();
}

EStep UGHWildlife::ExecuteWild(FStepContext& Frame, const GH::AI::FWildIntent& Intent)
{
    auto& Walker = Frame.Walker;
    const double Now = Frame.Now;
    auto* Actor = Walker.Beast.Get();
    if (!Actor || Actor != &Frame.Beast || Actor->GetWorld() != GetWorld() || Intent.Beast != Walker.Beast ||
        Actor->Encounter() != Intent.Encounter || Actor->Phase() != Intent.From ||
        Actor->Health() <= 0 || Actor->StaggerEnd() > Now) return EStep::Stale;

    auto& Beast = *Actor;
    AGHPlanetCharacter* Target = nullptr;
    if (Intent.From == Phase::Chase || Intent.Op == EWildOp::Acquire)
    {
        Target = GH::AI::ResolveCombatant(Intent.Target, GetWorld());
        if (!Target || (Intent.From == Phase::Chase && Beast.TargetIntent() != Intent.Target))
            return EStep::Stale;
    }

    if (Intent.Op != EWildOp::Approach && Intent.Op != EWildOp::GoHome) Walker.Navigation.Reset();
    switch (Intent.Op)
    {
    case EWildOp::Acquire:
        Beast.SetPhase(Phase::Chase, Target);
        Walker.SyncTarget();
        break;
    case EWildOp::ResumeRoam:
        Walker.LostSteps = 0;
        Walker.Turn = Random.FRandRange(-90.f, 90.f);
        Beast.SetPhase(Phase::Roam);
        break;
    case EWildOp::GoHome:
        return Navigate(Frame, Intent, GH::Debug::Read(GetWorld(), EGHParam::WildReturn) * StepSeconds);
    case EWildOp::Return:
        Walker.LostSteps = 0;
        Beast.SetPhase(Phase::Return);
        break;
    case EWildOp::Walk:
        // 回巢后只计游荡期间的恢复，不补追击和回程时间。
        if (Beast.HealAfter && Now >= *Beast.HealAfter)
        {
            if (!Beast.SettleEffects()) return EStep::Stale;
            const int32 Gain = FMath::Max(1, Beast.LifeHealth / 20);
            Beast.HitPoints = FMath::Min(Beast.HitPoints + Gain, Beast.LifeHealth);
            if (Beast.HitPoints == Beast.LifeHealth)
            {
                Beast.HealAfter.Reset();
                Beast.ClearPoison();
            }
            else Beast.HealAfter = Now + 1.;
        }
        Walk(Walker);
        break;
    case EWildOp::Warn:
        if (!Target || !Intent.Point) return EStep::Stale;
        Walker.LostSteps = 0;
        Beast.SetActorRotation(FRotationMatrix::MakeFromZX(Beast.GetActorUpVector(),
            *Intent.Point - Frame.Here).ToQuat());
        if (Walker.bInPack)
        {
            if (!Beast.HasSight(*Target, Frame.BiteRange, Frame.Sight))
                return EStep::Blocked;
            const auto* Order = Pack.OrderFor(Beast);
            auto Permit = Pack.TryReserveAttack(Beast, Intent.Target, Order ? Order->OrderId : 0, Now);
            if (!Permit) return EStep::Blocked;
            Walker.Permit = Permit;
        }
        Beast.SetPhase(Phase::Windup);
        if (Walker.Permit)
        {
            if (Beast.Phase() != Phase::Windup || Beast.TargetIntent() != Intent.Target || !Intent.Target.Current())
            {
                OnWindupEnded(Beast);
                return EStep::Stale;
            }
            const auto* Identity = Target->GetPlayerState();
            UE_LOG(LogTemp, Display, TEXT("PackHunt warn member=%d target=%d serial=%llu"),
                Beast.GetNumber(), Identity ? Identity->GetPlayerId() : INDEX_NONE, Walker.Permit->Serial);
        }
        break;
    case EWildOp::Approach:
        if (!Target || (Intent.Goal == GH::AI::EWildGoal::Bite && !Frame.Observation.bVisible)) return EStep::Stale;
        return Navigate(Frame, Intent, GH::Debug::Read(GetWorld(), EGHParam::WildChase) * StepSeconds);
    case EWildOp::Hold:
        break;
    }
    return EStep::Applied;
}

void UGHWildlife::ResolvePursuit(FStepContext& Frame, EWildOp Op, EStep Result)
{
    auto& Beast = Frame.Beast;
    auto& Walker = Frame.Walker;
    const auto& In = Frame.Observation;
    // 迈步可能同步触发受击，旧观察只能写回原来追踪的那一条生命。
    const auto* Target = In.Focus.Current();
    if (!IsValid(&Beast) || Beast.Encounter() != In.Encounter || Beast.Phase() != Phase::Chase ||
        Beast.bNewTarget || !Target || Beast.TargetIntent() != In.Focus) return;
    // 到达记忆点后原地等待，仍可响应近身威胁，失去目击的时间继续累计。
    const bool Advanced = Op == EWildOp::Approach && (Result == EStep::Applied ||
        (Result == EStep::Arrived && !Frame.Here.Equals(Beast.GetActorLocation())));
#if WITH_DEV_AUTOMATION_TESTS
    if (bArcheryTest)
        UE_LOG(LogTemp, Display, TEXT("WildArchery chase hp=%d range=%.1f home=%.1f sight=%d advance=%d lost=%d"),
            Beast.Health(), FVector::Distance(Frame.Here, Target->GetActorLocation()),
            Frame.FromHome, In.bVisible, Advanced, Walker.LostSteps);
#endif
    // 受阻时才查一次近身候选。不可见时保持原朝向，不使用墙后坐标转身。
    if (!Advanced && Frame.Players.Num() > 1)
    {
        FWildCostTimer Sense(Cost, &FWildCostStep::Sense);
        if (auto* Near = Frame.FindVisible(Frame.BiteRange))
        {
            Beast.SetPhase(Phase::Chase, Near);
            if (Beast.bNewTarget) TraceEvent(Beast, TEXT("Acquire"), TEXT("CloseThreat"), TEXT("Applied"));
            Walker.SyncTarget();
            Walker.LostSteps = 0;
            Beast.LastKnown = Near->GetActorLocation();
            return;
        }
    }
    if (!Advanced && In.bVisible)
        Beast.SetActorRotation(FRotationMatrix::MakeFromZX(Beast.GetActorUpVector(), *In.PursuitPoint - Frame.Here).ToQuat());
    if (In.bVisible && (Advanced || In.bLocalTarget))
        Walker.LostSteps = 0;
    else if (++Walker.LostSteps >= 15)
    {
        TraceEvent(Beast, TEXT("Return"), In.bVisible ? TEXT("Leash") : TEXT("LostSight"), TEXT("Timeout"));
        Walker.ResetPursuit();
        Beast.SetPhase(Phase::Return);
    }
}
