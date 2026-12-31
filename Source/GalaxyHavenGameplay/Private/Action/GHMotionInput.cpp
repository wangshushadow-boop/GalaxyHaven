#include "Action/GHMotionInput.h"
#include "Journey/GHJourney.h"
#include "Planet/GHPlanetCharacter.h"
#include "Combat/GHCombatTarget.h"

void FGHMotionInput::Capture(FGHJourneyRequest& Request, AGHPlanetCharacter& Pawn,
    int32 PressId, AActor* Target)
{
    const auto Action = Request.Action;
    auto& Motion = Request.Motion;
    Motion.Capture(Pawn);
    const FGHTargetScope Scope(Pawn);
    Motion.Encounter = Scope.Generation;
    if (Predicting != Motion)
    {
        *this = {};
        Predicting = Motion;
        FirstPawnRequest = Request.Id;
    }
    const bool bTraining = Action == EGHAction::Guard || Action == EGHAction::MultiHit;
    const bool bStrike = Action == EGHAction::Charge || Action == EGHAction::ReleaseCharge;
    if (bTraining && Motion.Encounter) Motion.Target = Scope.Personal.Get();
    if (Action == EGHAction::Charge)
    {
        Motion.PressEntry = Pawn.Hands().HeldEntry();
        ChargeRequest = Request.Id;
        ChargeTarget = Target;
        ChargeEncounter = GH::Combat::Generation(Target);
    }
    if (bStrike)
    {
        Motion.Target = ChargeTarget.Get();
        Motion.Encounter = ChargeEncounter;
    }
    if (Action == EGHAction::ReleaseCharge || Action == EGHAction::CancelCharge)
        Motion.ChargeId = PressId ? PressId : ChargeRequest;
    Pawn.Actions().Predict(Action, Request.Id, Motion.ChargeId, Action == EGHAction::Dash ? Request.DefinitionId : 0);
}

void FGHMotionInput::Resolve(const FGHReceipt& Receipt, AActor* Owner) const
{
    if (Receipt.Id < FirstPawnRequest) return;
    if (auto* Pawn = Predicting.Resolve(Owner)) Pawn->Actions().Resolve(Receipt.Id, Receipt.Motion);
}
