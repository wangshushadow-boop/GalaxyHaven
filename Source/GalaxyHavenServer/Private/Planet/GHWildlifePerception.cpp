#include "Planet/GHWildlife.h"
#include "Debug/GHDebug.h"
#include "Planet/GHPlanetCharacter.h"

namespace
{
    using Phase = EGHWildPhase;
    using GH::AI::FWildCostStep;
    using GH::AI::FWildCostTimer;
}

AGHPlanetCharacter* UGHWildlife::ResolvePlayer(const GH::AI::FPlayerRef& Ref, const UWorld* World)
{
    auto* Player = Ref.Pawn.Get();
    return Player && Player->GetWorld() == World && Player->IsPlayerControlled() &&
        Player->Health() > 0 && Player->Actions().Life() == Ref.Life ? Player : nullptr;
}

// 沿用原遍历顺序和闭区间。等距时后来的候选胜出，领地外只允许贴身自卫。
AGHPlanetCharacter* UGHWildlife::FStepContext::FindVisible(double Range) const
{
    AGHPlanetCharacter* Best = nullptr;
    for (auto* Player : Players)
    {
        const FVector Point = Player->GetActorLocation();
        const double Limit = InTerritory(Point) ? Range : FMath::Min(Range, BiteRange);
        if (!Beast.HasSight(*Player, Limit, Sight)) continue;
        Best = Player;
        Range = FVector::Distance(Here, Point);
    }
    return Best;
}

bool UGHWildlife::KeepTarget(FStepContext& Frame)
{
    FWildCostTimer Sense(Cost, &FWildCostStep::Sense);
    auto& Beast = Frame.Beast;
    auto& In = Frame.Observation;
    In.Focus = {Beast.Target(), Beast.FocusLife};
    auto* Target = ResolvePlayer(In.Focus, GetWorld());
    Frame.bProvoked = Frame.Now < Beast.ProvokedUntil;
    Frame.LoseRange = GH::Debug::Read(GetWorld(), EGHParam::WildLose);
    if (Frame.bProvoked)
        Frame.LoseRange = FMath::Max(Frame.LoseRange, GH::Debug::Read(GetWorld(), EGHParam::WildProvokedRange));

    In.bLocalTarget = Target && Frame.InTerritory(Target->GetActorLocation());
    In.bCanPursue = In.bLocalTarget || (Frame.bProvoked && Frame.FromHome <= Frame.Leash);
    // 越界后仍允许预警和收招走完，不能在领地边界重置攻击间隔。
    const double Limit = !In.bCanPursue && Beast.Phase() == Phase::Chase
        ? FMath::Min(Frame.LoseRange, Frame.BiteRange) : Frame.LoseRange;
    if (Target && FVector::DistSquared(Frame.Here, Target->GetActorLocation()) <= Limit * Limit) return true;
    TraceEvent(Beast, TEXT("Return"), !Target ? TEXT("InvalidTarget") :
        Limit < Frame.LoseRange ? TEXT("Leash") : TEXT("LostRange"), TEXT("Released"));
    Frame.Walker.ResetPursuit();
    Beast.SetPhase(Phase::Return);
    return false;
}

void UGHWildlife::Observe(FStepContext& Frame) const
{
    FWildCostTimer Sense(Cost, &FWildCostStep::Sense);
    auto& In = Frame.Observation;
    auto& Beast = Frame.Beast;
    In.Beast = Frame.Walker.Beast;
    In.Encounter = Beast.Encounter();
    In.Phase = Beast.Phase();
    if (In.Phase != Phase::Chase)
    {
        // 撤退期间只响应近身威胁。即使已经到家，也不在承诺期内重新追远处目标。
        const double Detection = Frame.Walker.Choice == EGHWildChoice::Withdraw
            ? Frame.BiteRange : GH::Debug::Read(GetWorld(), EGHParam::WildDetection);
        if (auto* Seen = Frame.FindVisible(Detection))
            In.Seen = GH::AI::FPlayerRef{Seen, Seen->Actions().Life()};
        else if (In.Phase == Phase::Return) In.bAtHome = GH::AI::AtHome(Frame.FromHome);
        else In.bOutsidePatrol = Frame.FromHome > GH::Debug::Read(GetWorld(), EGHParam::WildPatrol);
        return;
    }

    const auto* Target = Beast.Target();
    In.bVisible = Beast.HasSight(*Target, Frame.LoseRange, Frame.Sight);
    if (In.bVisible)
    {
        In.PursuitPoint = Target->GetActorLocation();
        // 本次亲眼看到的位置独立于后续动作。旧路径作废、等待攻击许可都不会抹掉这次目击。
        Beast.LastKnown = In.PursuitPoint;
        In.bCanStartBite = FVector::DistSquared(Frame.Here, *In.PursuitPoint) <= FMath::Square(Frame.BiteRange);
    }
    else
    {
        if (Frame.bProvoked) In.PursuitPoint = Beast.LastKnown;
        if (Frame.Walker.bInPack && In.bCanPursue)
        {
            const auto* Seen = Pack.Sighting();
            if (Seen && Seen->Target.Pawn == In.Focus.Pawn && Seen->Target.Life == In.Focus.Life &&
                Frame.InTerritory(Seen->LastSeenCm))
                In.PursuitPoint = Seen->LastSeenCm;
        }
    }
}
