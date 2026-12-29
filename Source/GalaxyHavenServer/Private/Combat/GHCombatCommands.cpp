#include "Action/GHMotionCommands.h"
#include "Journey/GHJourney.h"
#include "Combat/GHTrainingBeast.h"
#include "Planet/GHPlanetCharacter.h"
#include "Planet/GHWildBeast.h"

namespace GH::Combat
{
    using A = EGHAction;
    using R = EGHResult;

    EGHResult HandleMelee(AGHPlanetCharacter& Player, const FGHJourneyRequest& Request, AGHFieldStation* Camp)
    {
        const auto& Intent = Request.Motion;
        if (Request.Action != A::CancelCharge && (Intent.WildTarget || Intent.TrainingTarget) &&
            PrepareSight(*Player.GetWorld()) && !IsValid(&Player)) return R::Stale;
        auto& Moves = Player.Actions();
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

    EGHResult HandleTraining(AGHPlanetCharacter& Player, EGHAction Action, const FGHMotionIntent& Intent, AGHFieldStation* Camp)
    {
        if (PrepareSight(*Player.GetWorld()) && !IsValid(&Player)) return R::Stale;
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
}
