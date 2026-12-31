#include "Action/GHMotionInput.h"
#include "Journey/GHJourney.h"
#include "GameFramework/Controller.h"
#include "Planet/GHPlanetCharacter.h"
#include "Combat/GHCombatTarget.h"

bool FGHMotionIntent::Matches(const AGHPlanetCharacter& Actor) const
{
    return Fighter == &Actor && Life == Actor.Actions().Life();
}

void FGHMotionInput::Capture(FGHJourneyRequest& Request, AGHPlanetCharacter* Pawn,
    int32 PressId, AActor* Target)
{
    const auto Action = Request.Action;
    auto& Motion = Request.Motion;
    if (!Pawn) return;
    const FGHTargetScope Scope(*Pawn);
    Motion.Encounter = Scope.Generation;
    if (PredictingPawn.Get() != Pawn || PredictingLife != Pawn->Actions().Life())
    {
        *this = {};
        PredictingPawn = Pawn;
        PredictingLife = Pawn->Actions().Life();
        FirstPawnRequest = Request.Id;
    }
    const bool bTraining = Action == EGHAction::Guard || Action == EGHAction::MultiHit;
    const bool bStrike = Action == EGHAction::Charge || Action == EGHAction::ReleaseCharge;
    if (bTraining || bStrike || Action == EGHAction::Dash || Action == EGHAction::CancelCharge)
    {
        Motion.Fighter = Pawn;
        Motion.Life = PredictingLife;
    }
    if (bTraining && Motion.Encounter) Motion.Target = Scope.Personal.Get();
    if (Action == EGHAction::Charge)
    {
        Motion.PressEntry = Pawn->Hands().HeldEntry();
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
    Pawn->Actions().Predict(Action, Request.Id, Motion.ChargeId, Action == EGHAction::Dash ? Request.DefinitionId : 0);
}

void FGHMotionInput::Resolve(const FGHReceipt& Receipt, AActor* Owner) const
{
    if (Receipt.Id >= FirstPawnRequest && PredictingPawn.IsValid() &&
        PredictingPawn->GetController() == Owner && PredictingPawn->Actions().Life() == PredictingLife)
        PredictingPawn->Actions().Resolve(Receipt.Id, Receipt.Motion);
}
