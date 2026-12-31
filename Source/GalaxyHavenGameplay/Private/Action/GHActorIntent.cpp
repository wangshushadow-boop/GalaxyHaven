#include "Action/GHActorIntent.h"
#include "GameFramework/PlayerController.h"
#include "Planet/GHPlanetCharacter.h"

FGHActionEpoch::FGHActionEpoch(const AGHPlanetCharacter& Actor)
    : FGHActionEpoch(Actor.ControlId(), Actor.Actions().Life()) {}

bool FGHActionEpoch::Matches(const AGHPlanetCharacter& Actor) const
{
    return Actor.MatchesControl(Control) && Life == Actor.Actions().Life();
}

FGHActorIntent::FGHActorIntent(AGHPlanetCharacter& Actor)
    : FGHActionEpoch(Actor), Source(&Actor) {}

static AGHPlanetCharacter* ControlledPawn(const AActor* Controller)
{
    const auto* PC = Cast<APlayerController>(Controller);
    auto* Pawn = IsValid(PC) ? PC->GetPawn<AGHPlanetCharacter>() : nullptr;
    return IsValid(Pawn) && Pawn->GetController() == PC ? Pawn : nullptr;
}

FGHActorIntent FGHActorIntent::From(const AActor* Controller)
{
    auto* Pawn = ControlledPawn(Controller);
    return Pawn ? FGHActorIntent(*Pawn) : FGHActorIntent{};
}

bool FGHActorIntent::Matches(const AGHPlanetCharacter& Actor) const
{
    return Source.Get() == &Actor && FGHActionEpoch::Matches(Actor);
}

AGHPlanetCharacter* FGHActorIntent::Current() const
{
    auto* Pawn = Source.Get();
    return Pawn && FGHActionEpoch::Matches(*Pawn) ? Pawn : nullptr;
}

AGHPlanetCharacter* FGHActorIntent::Resolve(const AActor* Controller) const
{
    auto* Pawn = ControlledPawn(Controller);
    return Pawn && Matches(*Pawn) ? Pawn : nullptr;
}
