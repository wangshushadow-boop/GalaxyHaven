#include "Journey/GHJourneyHandlers.h"
#include "Combat/GHTrainingBeast.h"
#include "Planet/GHPlanetCharacter.h"
#include "Planet/GHWildBeast.h"

namespace GH::Journey::Server
{
    using A = EGHAction;
    using R = EGHResult;

    static R MeleeAction(AGHPlanetCharacter& Player, const FGHJourneyRequest& Request, AGHFieldStation* Camp)
    {
        auto& Moves = Player.Actions();
        const auto& Intent = Request.Motion;
        // 松手即消费本次按压。即使目标已失效，旧编号也不能取消后续按压。
        const auto Reject = [&](R Reason)
        {
            if (Request.Action == A::ReleaseCharge && Moves.AuthorityFrame().PressId == Intent.ChargeId)
                Moves.CancelPress(Intent.ChargeId);
            return Reason;
        };
        if (Request.DefinitionId || Request.CatalogVersion || Request.Stock != FGHStockCraftIntent{}) return Reject(R::Invalid);
        if (Request.Action == A::CancelCharge)
            return Moves.CancelPress(Intent.ChargeId) ? R::Success : R::NotReady;
        if (Player.Ranged().DrawingBow()) return Reject(R::Blocked);

        // 野怪和空挥独立于营地。训练兽必须属于自己的营地。
        AGHBeast* Target = Intent.WildTarget.Get();
        if (Intent.TrainingTarget)
        {
            if (Target || !IsValid(Camp) || Intent.TrainingTarget != Camp->Beast) return Reject(R::NoTarget);
            Target = Intent.TrainingTarget.Get();
        }
        if (Target && (!IsValid(Target) || !Target->Health())) return Reject(R::NoTarget);
        if (Intent.Encounter != (Target ? Target->Encounter() : 0) || Intent.Fighter != &Player ||
            Intent.Life != Moves.Life()) return Reject(R::Stale);
        if (Request.Action == A::Charge)
        {
            if (Intent.PressEntry != Player.Hands().HeldEntry()) return R::Stale;
            return (!Target || Target->CanReach(Player)) && Moves.Press(Request.Id, Target) ? R::Success : R::Blocked;
        }
        if (!Intent.ChargeId || Moves.AuthorityFrame().PressId != Intent.ChargeId) return R::NotReady;
        return Moves.Release(Intent.ChargeId, Intent.Encounter, Target) ? R::Success : R::Blocked;
    }

    static R TrainingAction(AGHPlanetCharacter& Player, EGHAction Action, const FGHMotionIntent& Intent, AGHFieldStation* Camp)
    {
        if (Player.Ranged().DrawingBow()) return R::Blocked;
        if (!IsValid(Camp)) return R::NotReady;
        if (!UGHTrainingRules::PracticeEnabled()) return R::Invalid;
        if (!IsValid(Camp->Beast) || !Camp->Beast->Health()) return R::NoTarget;
        auto& Moves = Player.Actions();
        if (Intent.Fighter != &Player || Intent.Life != Moves.Life() || Intent.TrainingTarget != Camp->Beast ||
            Intent.Encounter != Camp->Beast->Encounter()) return R::Stale;
        const auto Motion = Action == A::Guard ? EGHMotion::Guard : EGHMotion::MultiHit;
        return Moves.StartTraining(Motion, *Camp->Beast) ? R::Success : R::Blocked;
    }

    static R MoveAction(AGHPlanetCharacter& Player, const FGHJourneyRequest& Request, AGHFieldStation* Camp,
        const FGHSkillBook& Skills)
    {
        if (Request.Action == A::Dismount)
            return Player.Actions().Allows(EGHMotion::Dismount) && Player.Mount().TryDismount() ? R::Success : R::Blocked;
        if (Request.Action == A::Dash)
        {
            if (Request.Motion.Fighter != &Player || Request.Motion.Life != Player.Actions().Life()) return R::Stale;
            if (!Skills.Knows(Request.DefinitionId)) return R::NotReady;
            bool bExhausted = false;
            if (Player.TryDash(Request.DefinitionId, &bExhausted)) return R::Success;
            return bExhausted ? R::Exhausted : R::Cooldown;
        }
        if (!IsValid(Camp)) return R::NotReady;
        if (!Camp->InReach(Player)) return R::TooFar;
        if (!Player.Actions().Allows(EGHMotion::Mount) || Player.WinchTool().State().A.Id ||
            !Player.Mount().TryMount()) return R::Blocked;
        return R::Success;
    }

    EGHResult ExecuteMotion(ERoute Kind, AGHPlanetCharacter& Player, const FGHJourneyRequest& Intent,
        AGHFieldStation* Camp, const FGHSkillBook& Skills)
    {
        // 空手按压、松手和练习起招会先校验目标是否可达。
        const bool bCheckSight = Kind == ERoute::Training || (Kind == ERoute::Melee &&
            Intent.Action != A::CancelCharge && (Intent.Motion.WildTarget || Intent.Motion.TrainingTarget));
        if (bCheckSight && GH::Combat::PrepareSight(*Player.GetWorld()) && !IsValid(&Player)) return R::Stale;
        switch (Kind)
        {
        case ERoute::Melee: return MeleeAction(Player, Intent, Camp);
        case ERoute::Training: return TrainingAction(Player, Intent.Action, Intent.Motion, Camp);
        case ERoute::Movement: return MoveAction(Player, Intent, Camp, Skills);
        default: return R::Invalid;
        }
    }
}
