#include "Journey/GHJourneyInput.h"
#include "Journey/GHJourney.h"
#include "Combat/GHTrainingBeast.h"
#include "GameFramework/Controller.h"
#include "Planet/GHPlanetCharacter.h"
#include "Planet/GHWildBeast.h"

void FGHJourneyInput::Capture(FGHJourneyRequest& Request, AGHPlanetCharacter* Pawn,
    AGHFieldStation* Camp, int32 PressId, AGHBeast* Target)
{
    const auto Action = Request.Action;
    auto& Motion = Request.Motion;
    Motion.Encounter = IsValid(Camp) && IsValid(Camp->Beast) ? Camp->Beast->Encounter() : 0;
    if (!Pawn) return;
    if (PredictingPawn.Get() != Pawn)
    {
        *this = {};
        PredictingPawn = Pawn;
        FirstPawnRequest = Request.Id;
    }
    if (Action == EGHAction::Dash || Action == EGHAction::Guard || Action == EGHAction::MultiHit)
    {
        Motion.Fighter = Pawn;
        if (Action != EGHAction::Dash && Motion.Encounter) Motion.TrainingTarget = Camp->Beast.Get();
        Motion.Life = Pawn->Actions().Life();
    }
    if (Action == EGHAction::Charge)
    {
        Motion.PressEntry = Pawn->Hands().HeldEntry();
        ChargeRequest = Request.Id;
        ChargeTarget = Target;
        ChargeEncounter = Target ? Target->Encounter() : 0;
        ChargeLife = Pawn->Actions().Life();
    }
    if (Action == EGHAction::Charge || Action == EGHAction::ReleaseCharge)
    {
        Motion.Fighter = Pawn;
        Motion.WildTarget = Cast<AGHWildBeast>(ChargeTarget.Get());
        Motion.TrainingTarget = Cast<AGHTrainingBeast>(ChargeTarget.Get());
        Motion.Encounter = ChargeEncounter;
        Motion.Life = ChargeLife;
    }
    if (Action == EGHAction::ReleaseCharge || Action == EGHAction::CancelCharge)
        Motion.ChargeId = PressId ? PressId : ChargeRequest;
    Pawn->Actions().Predict(Action, Request.Id, Motion.ChargeId, Action == EGHAction::Dash ? Request.DefinitionId : 0);
}

void FGHJourneyInput::Resolve(const FGHReceipt& Receipt, AActor* Owner) const
{
    if (Receipt.Id >= FirstPawnRequest && PredictingPawn.IsValid() && PredictingPawn->GetController() == Owner)
        PredictingPawn->Actions().Resolve(Receipt.Id, Receipt.Motion);
}
