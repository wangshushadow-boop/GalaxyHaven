#include "Action/GHMotionInput.h"
#include "Journey/GHJourney.h"
#include "GameFramework/Controller.h"
#include "Planet/GHPlanetCharacter.h"
#include "Combat/GHCombatTarget.h"

void FGHMotionInput::Capture(FGHJourneyRequest& Request, AGHPlanetCharacter* Pawn,
    int32 PressId, AActor* Target)
{
    const auto Action = Request.Action;
    auto& Motion = Request.Motion;
    if (!Pawn) return;
    const FGHTargetScope Scope(*Pawn);
    Motion.Encounter = Scope.Generation;
    if (PredictingPawn.Get() != Pawn)
    {
        *this = {};
        PredictingPawn = Pawn;
        FirstPawnRequest = Request.Id;
    }
    if (Action == EGHAction::Dash || Action == EGHAction::Guard || Action == EGHAction::MultiHit)
    {
        Motion.Fighter = Pawn;
        if (Action != EGHAction::Dash && Motion.Encounter) Motion.Target = Scope.Personal.Get();
        Motion.Life = Pawn->Actions().Life();
    }
    if (Action == EGHAction::Charge)
    {
        Motion.PressEntry = Pawn->Hands().HeldEntry();
        ChargeRequest = Request.Id;
        ChargeTarget = Target;
        ChargeEncounter = GH::Combat::Generation(Target);
        ChargeLife = Pawn->Actions().Life();
    }
    if (Action == EGHAction::Charge || Action == EGHAction::ReleaseCharge)
    {
        Motion.Fighter = Pawn;
        Motion.Target = ChargeTarget.Get();
        Motion.Encounter = ChargeEncounter;
        Motion.Life = ChargeLife;
    }
    if (Action == EGHAction::ReleaseCharge || Action == EGHAction::CancelCharge)
        Motion.ChargeId = PressId ? PressId : ChargeRequest;
    Pawn->Actions().Predict(Action, Request.Id, Motion.ChargeId, Action == EGHAction::Dash ? Request.DefinitionId : 0);
}

void FGHMotionInput::Resolve(const FGHReceipt& Receipt, AActor* Owner) const
{
    if (Receipt.Id >= FirstPawnRequest && PredictingPawn.IsValid() && PredictingPawn->GetController() == Owner)
        PredictingPawn->Actions().Resolve(Receipt.Id, Receipt.Motion);
}
