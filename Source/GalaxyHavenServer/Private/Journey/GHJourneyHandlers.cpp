#include "Journey/GHJourneyHandlers.h"
#include "Combat/GHTrainingBeast.h"
#include "EngineUtils.h"
#include "Planet/GHPlanetCharacter.h"
#include "Planet/GHWildBeast.h"

namespace GH::Journey::Server
{
    using A = EGHAction;
    using R = EGHResult;

    ERoute Route(EGHAction Action)
    {
        switch (Action)
        {
        case A::Open: case A::Hunt: return ERoute::Camp;
        case A::Charge: case A::ReleaseCharge: case A::CancelCharge: return ERoute::Melee;
        case A::Guard: case A::MultiHit: return ERoute::Training;
        case A::Dash: case A::Mount: case A::Dismount: return ERoute::Movement;
        case A::Harvest: case A::Mine: return ERoute::Resource;
        case A::StockCraft: return ERoute::StockCraft;
        case A::Start: case A::StartRecipe: case A::Collect: case A::BuildMill: return ERoute::Production;
        case A::Craft: case A::CraftRecipe: case A::Wear: case A::Remove: return ERoute::Equipment;
        case A::Accept: case A::TurnIn: case A::Loot: return ERoute::Progress;
        case A::Learn: return ERoute::Learning;
        case A::SellMetal: case A::SellWood: case A::BuyBrick: case A::BuyMetal: case A::Trade: return ERoute::Trade;
        case A::Attack: // 进度事件只接收来自训练兽的击败通知。
        default: return ERoute::Invalid;
        }
    }

    bool IsTransaction(ERoute Kind)
    {
        switch (Kind)
        {
        case ERoute::StockCraft: case ERoute::Resource: case ERoute::Production: case ERoute::Equipment:
        case ERoute::Progress: case ERoute::Learning: case ERoute::Trade: return true;
        default: return false;
        }
    }

    static AGHFieldStation* OpenCamp(AGHPlanetCharacter& Player)
    {
        UWorld* World = Player.GetWorld();
        for (auto* Station : TActorRange<AGHFieldStation>(World))
            if (!Station->FloorId) return Station;

        const FVector Up = Player.GetActorUpVector();
        const FCollisionQueryParams Query(SCENE_QUERY_STAT(CampGround), true, &Player);
        for (int32 I = 0; I < 8; ++I)
        {
            const FVector P = Player.GetActorLocation() + Player.GetActorRightVector().RotateAngleAxis(45 * I, Up) * 200;
            FHitResult Hit;
            if (!World->LineTraceSingleByChannel(Hit, P + Up * 150, P - Up * 400, ECC_Visibility, Query) ||
                !Hit.GetComponent()->ComponentHasTag(TEXT("HomeSurface")) || Up.Dot(Hit.ImpactNormal) < .8) continue;
            auto* Camp = World->SpawnActor<AGHFieldStation>(Hit.ImpactPoint, Player.GetActorRotation());
            if (!Camp) return nullptr;
            const FGuid Seed = FGuid::NewGuid();
            Camp->SessionSeed = (uint64(Seed.A) << 32) | Seed.B;
            return Camp;
        }
        return nullptr;
    }

    static R CampAction(const FContext& C, AGHFieldStation*& Opened)
    {
        auto* Camp = C.Journal.Camp.Get();
        if (C.Intent.Action == A::Open)
        {
            if (IsValid(Camp)) return R::Success;
            if (C.Journal.Revision >= MAX_int32 - 2) return R::Stale;
            Opened = OpenCamp(C.Player);
            return Opened ? R::Success : R::NoFloor;
        }
        if (C.Player.Hands().DrawingBow()) return R::Blocked;
        if (!IsValid(Camp)) return R::NotReady;
        if (!C.Player.Actions().Allows(EGHMotion::Interact)) return R::Blocked;
        if (!Camp->InReach(C.Player)) return R::TooFar;
        if (C.Intent.Journal < C.Journal.QuestChanged || C.Intent.Journal > C.Journal.Revision) return R::Stale;
        const bool bHunting = C.Journal.Quest == EGHQuest::Active;
        const int32 MonsterId = bHunting ? C.Journal.QuestMonsterId : GH::Quests::DefaultMonster;
        if (IsValid(Camp->Beast))
        {
            if (!bHunting || Camp->Beast->MonsterId() == MonsterId) return R::Already;
            if (C.Intent.Encounter != Camp->Beast->Encounter()) return R::Stale;
            return Camp->Beast->ChangeMonster(MonsterId) ? R::Success : R::Busy;
        }
        Camp->Beast = AGHTrainingBeast::SpawnNear(C.Player, MonsterId);
        Camp->ForceNetUpdate();
        return Camp->Beast ? R::Success : R::NoTarget;
    }

    static R MeleeAction(const FContext& C)
    {
        auto& Moves = C.Player.Actions();
        const auto& Intent = C.Intent;
        // 松手即消费本次按压。即使目标已失效，旧编号也不能取消后续按压。
        const auto Reject = [&](R Reason)
        {
            if (Intent.Action == A::ReleaseCharge && Moves.AuthorityFrame().PressId == Intent.ChargeId)
                Moves.CancelPress(Intent.ChargeId);
            return Reason;
        };
        if (Intent.DefinitionId || Intent.CatalogVersion) return Reject(R::Invalid);
        if (Intent.Action == A::CancelCharge)
            return Moves.CancelPress(Intent.ChargeId) ? R::Success : R::NotReady;
        if (C.Player.Hands().DrawingBow()) return Reject(R::Blocked);

        // 野怪和空挥独立于营地。训练兽必须属于自己的营地。
        AGHBeast* Target = Intent.WildTarget.Get();
        if (Intent.TrainingTarget)
        {
            const auto* Camp = C.Journal.Camp.Get();
            if (Target || !IsValid(Camp) || Intent.TrainingTarget != Camp->Beast) return Reject(R::NoTarget);
            Target = Intent.TrainingTarget.Get();
        }
        if (Target && (!IsValid(Target) || !Target->Health())) return Reject(R::NoTarget);
        if (Intent.Encounter != (Target ? Target->Encounter() : 0) || Intent.Fighter != &C.Player ||
            Intent.Life != Moves.Life()) return Reject(R::Stale);
        if (Intent.Action == A::Charge)
        {
            if (Intent.PressEntry != C.Player.Hands().HeldEntry()) return R::Stale;
            return (!Target || Target->CanReach(C.Player)) && Moves.Press(Intent.Id, Target) ? R::Success : R::Blocked;
        }
        if (!Intent.ChargeId || Moves.AuthorityFrame().PressId != Intent.ChargeId) return R::NotReady;
        return Moves.Release(Intent.ChargeId, Intent.Encounter, Target) ? R::Success : R::Blocked;
    }

    static R TrainingAction(const FContext& C)
    {
        if (C.Player.Hands().DrawingBow()) return R::Blocked;
        const auto* Camp = C.Journal.Camp.Get();
        if (!IsValid(Camp)) return R::NotReady;
        if (!UGHTrainingRules::PracticeEnabled()) return R::Invalid;
        if (!IsValid(Camp->Beast) || !Camp->Beast->Health()) return R::NoTarget;
        const auto& Intent = C.Intent;
        auto& Moves = C.Player.Actions();
        if (Intent.Fighter != &C.Player || Intent.Life != Moves.Life() || Intent.TrainingTarget != Camp->Beast ||
            Intent.Encounter != Camp->Beast->Encounter()) return R::Stale;
        const auto Motion = Intent.Action == A::Guard ? EGHMotion::Guard : EGHMotion::MultiHit;
        return Moves.StartTraining(Motion, *Camp->Beast) ? R::Success : R::Blocked;
    }

    static R MoveAction(const FContext& C)
    {
        auto& Player = C.Player;
        if (C.Intent.Action == A::Dismount)
            return Player.Actions().Allows(EGHMotion::Dismount) && Player.Mount().TryDismount() ? R::Success : R::Blocked;
        if (C.Intent.Action == A::Dash)
        {
            if (C.Intent.Fighter != &Player || C.Intent.Life != Player.Actions().Life()) return R::Stale;
            if (!C.Journal.KnowsSkill(C.Intent.DefinitionId)) return R::NotReady;
            bool bExhausted = false;
            if (Player.TryDash(C.Intent.DefinitionId, &bExhausted)) return R::Success;
            return bExhausted ? R::Exhausted : R::Cooldown;
        }
        const auto* Camp = C.Journal.Camp.Get();
        if (!IsValid(Camp)) return R::NotReady;
        if (!Camp->InReach(Player)) return R::TooFar;
        if (!Player.Actions().Allows(EGHMotion::Mount) || Player.GetWinch().A.Id ||
            !Player.Mount().TryMount()) return R::Blocked;
        return R::Success;
    }

    EGHResult Execute(ERoute Kind, const FContext& C, AGHFieldStation*& Opened)
    {
        switch (Kind)
        {
        case ERoute::Camp: return CampAction(C, Opened);
        case ERoute::Melee: return MeleeAction(C);
        case ERoute::Training: return TrainingAction(C);
        case ERoute::Movement: return MoveAction(C);
        default: return R::Invalid;
        }
    }
}
