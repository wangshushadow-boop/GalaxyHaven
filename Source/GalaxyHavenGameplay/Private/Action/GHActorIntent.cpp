#include "Action/GHActorIntent.h"
#include "GameFramework/PlayerController.h"
#include "Planet/GHPlanetCharacter.h"
#include "Players/GHPlayerSession.h"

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

FGHActorAuthority::FGHActorAuthority(const FGHActorIntent& Intent, UGHPlayerSession& Owner)
    : Actor(Intent), Session(&Owner), Binding(Owner.BindingId()) {}

FGHActorAuthority::FGHActorAuthority(AGHPlanetCharacter& Pawn) : Actor(Pawn)
{
    if (const auto* Owner = Pawn.GetController())
        Session = Owner->FindComponentByClass<UGHPlayerSession>();
    if (auto* Live = Session.Get()) Binding = Live->BindingId();
}

FGHActorAuthority FGHActorAuthority::From(const AActor* Controller)
{
    auto* Pawn = ControlledPawn(Controller);
    return Pawn ? FGHActorAuthority(*Pawn) : FGHActorAuthority{};
}

UGHPlayerSession* FGHActorAuthority::BoundSession() const
{
    auto* Live = Session.Get();
    return Binding && Live && Live->BindingId() == Binding ? Live : nullptr;
}

AGHPlanetCharacter* FGHActorAuthority::Player() const
{
    const auto* Live = BoundSession();
    return Live ? Actor.Resolve(Live->GetOwner()) : nullptr;
}

AGHPlanetCharacter* FGHActorAuthority::Current() const
{
    if (Binding) return Player();
    auto* Pawn = Actor.Current();
    return Pawn && *this == FGHActorAuthority(*Pawn) ? Pawn : nullptr;
}
