#include "AI/GHWildDecision.h"

namespace GH::AI
{
    FWildIntent DecideWild(const FWildObservation& In, TOptional<EGHWildChoice> Choice)
    {
        using enum EWildOp;
        using R = EWildReason;
        const auto Choose = [&](EWildOp Op, R Reason, EWildGoal Goal = EWildGoal::Point)
        {
            return FWildIntent{In.Beast, In.Encounter, In.Phase, Op, Reason, In.Focus, In.PursuitPoint, Goal};
        };

        if (In.Phase == EGHWildPhase::Roam || In.Phase == EGHWildPhase::Return)
        {
            if (In.Seen)
                return {In.Beast, In.Encounter, In.Phase, Acquire, R::Sighted, *In.Seen, {}};
            if (In.Phase == EGHWildPhase::Return)
                return In.bAtHome ? Choose(ResumeRoam, R::Home) : Choose(GoHome, R::Home, EWildGoal::Home);
            return In.bOutsidePatrol ? Choose(Return, R::Leash) : Choose(Walk, R::Patrol);
        }

        // 越界只允许近身自卫。预警、收招和倒地由模拟器推进，不能在这里重新选招。
        if (In.Phase != EGHWildPhase::Chase) return Choose(Hold, R::Committed);
        if (In.bVisible && In.bCanStartBite) return Choose(Warn, R::InReach);
        if (Choice == EGHWildChoice::Withdraw) return Choose(Return, R::Withdraw);
        if (!In.bCanPursue) return Choose(Hold, R::Leash);
        if (!In.PursuitPoint) return Choose(Hold, R::LostSight);
        if (!Choice) return Choose(Hold, R::Committed);
        return In.bVisible ? Choose(Approach, R::Sighted, EWildGoal::Bite) : Choose(Approach, R::Tracking);
    }
}
