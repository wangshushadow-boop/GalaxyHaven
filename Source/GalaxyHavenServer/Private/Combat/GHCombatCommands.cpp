#include "Action/GHMotionCommands.h"
#include "Planet/GHPlanetCatalog.h"
#include "Journey/GHJourneyHandlers.h"
#include "Combat/GHMonsterCatalog.h"
#include "Combat/GHTrainingBeast.h"
#include "Planet/GHPlanetCharacter.h"
#include "Combat/GHCombatTarget.h"

namespace GH::Combat
{
    using A = EGHAction;
    using R = EGHResult;

    EGHResult HandleHunt(const GH::Journey::Server::FContext& C)
    {
        auto* Camp = C.Journal.Camp.Get();
        if (C.Player.Ranged().DrawingBow()) return R::Blocked;
        if (!IsValid(Camp)) return R::NotReady;
        if (!C.Player.Actions().Allows(EGHMotion::Interact)) return R::Blocked;
        if (!AGHFieldStation::AtTraining(C.Player)) return R::TooFar;
        if (C.Intent.Journal < C.Journal.QuestChanged || C.Intent.Journal > C.Journal.Revision) return R::Stale;
        if (!C.Journal.Quest.CanSummon()) return R::Blocked;
        // 空营地只接受遭遇号为 0 的召唤，旧的换种请求不能触发重召。
        const bool bHasBeast = IsValid(Camp->Beast);
        if (C.Intent.Motion.Encounter != (bHasBeast ? Camp->Beast->Encounter() : 0)) return R::Stale;
        const auto* Hunt = C.Journal.Quest.CampHunt(C.Intent.DefinitionId);
        if (C.Intent.DefinitionId && !Hunt) return R::NotReady;
        const int32 MonsterId = Hunt ? Hunt->MonsterId : GH::Monsters::DefaultMonster;
        if (bHasBeast)
        {
            if (!Hunt || Camp->Beast->MonsterId() == MonsterId) return R::Already;
            return Camp->Beast->ChangeMonster(MonsterId) ? R::Success : R::Busy;
        }
        return Camp->SummonBeast(C.Player, MonsterId);
    }

    EGHResult HandleMelee(AGHPlanetCharacter& Player, const FGHJourneyRequest& Request)
    {
        const auto& Intent = Request.Motion;
        if (Request.Action != A::CancelCharge && Intent.Target &&
            PrepareSight(*Player.GetWorld()) && !IsValid(&Player)) return R::Stale;
        auto& Moves = Player.Actions();
        // 松手即消费本次按压。即使目标已失效，旧编号也不能取消后续按压。
        const auto Reject = [&](R Reason)
        {
            if (Request.Action == A::ReleaseCharge && Moves.AuthorityFrame().PressId == Intent.ChargeId)
                Moves.CancelPress(Intent.ChargeId);
            return Reason;
        };
        if (Request.DefinitionId || Request.CatalogVersion || Request.EquipmentSlot != INDEX_NONE ||
            Request.Stock != FGHStockCraftIntent{}) return Reject(R::Invalid);
        if (Request.Action == A::CancelCharge)
            return Moves.CancelPress(Intent.ChargeId) ? R::Success : R::NotReady;
        if (Player.Ranged().DrawingBow() || GH::Planet::Protected(*Player.GetWorld(), Player.GetActorLocation()))
            return Reject(R::Blocked);

        auto* Target = Intent.Target.Get();
        const auto* Receiver = Eligible(Target, Player);
        if (Target && !Receiver) return Reject(R::NoTarget);
        if (Intent.Encounter != (Receiver ? Receiver->Encounter() : 0) || Intent.Fighter != &Player ||
            Intent.Life != Moves.Life()) return Reject(R::Stale);
        if (Request.Action == A::Charge)
        {
            if (Intent.PressEntry != Player.Hands().HeldEntry()) return R::Stale;
            return (!Receiver || Receiver->CanReach(Player)) && Moves.Press(Request.Id, Target) ? R::Success : R::Blocked;
        }
        if (!Intent.ChargeId || Moves.AuthorityFrame().PressId != Intent.ChargeId) return R::NotReady;
        return Moves.Release(Intent.ChargeId, Intent.Encounter, Target) ? R::Success : R::Blocked;
    }

    EGHResult HandleTraining(AGHPlanetCharacter& Player, EGHAction Action, const FGHMotionIntent& Intent, AGHFieldStation* Camp)
    {
        if (PrepareSight(*Player.GetWorld()) && !IsValid(&Player)) return R::Stale;
        if (Player.Ranged().DrawingBow() || GH::Planet::Protected(*Player.GetWorld(), Player.GetActorLocation()))
            return R::Blocked;
        if (!IsValid(Camp)) return R::NotReady;
        if (!UGHTrainingRules::PracticeEnabled()) return R::Invalid;
        if (!IsValid(Camp->Beast) || !Camp->Beast->Health()) return R::NoTarget;
        auto& Moves = Player.Actions();
        if (Intent.Fighter != &Player || Intent.Life != Moves.Life() || Intent.Target.Get() != Camp->Beast.Get() ||
            Intent.Encounter != Camp->Beast->Encounter()) return R::Stale;
        const auto Motion = Action == A::Guard ? EGHMotion::Guard : EGHMotion::MultiHit;
        return Moves.StartTraining(Motion, *Camp->Beast) ? R::Success : R::Blocked;
    }
}
