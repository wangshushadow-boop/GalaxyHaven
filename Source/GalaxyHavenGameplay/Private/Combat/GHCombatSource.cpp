#include "Combat/GHCombatSource.h"
#include "GameFramework/Controller.h"
#include "Planet/GHPlanetCharacter.h"
#include "Players/GHPlayerSession.h"

FGHCombatSource::FGHCombatSource(AGHPlanetCharacter& Player) : Actor(Player)
{
    if (const auto* Owner = Player.GetController())
        Session = Owner->FindComponentByClass<UGHPlayerSession>();
    if (Session.IsValid()) Binding = Session->BindingId();
}

AGHPlanetCharacter* FGHCombatSource::Current() const
{
    if (Binding)
    {
        const auto* Live = Session.Get();
        return Live && Live->BindingId() == Binding ? Actor.Resolve(Live->GetOwner()) : nullptr;
    }
    auto* Pawn = Actor.Current();
    return Pawn && *this == FGHCombatSource(*Pawn) ? Pawn : nullptr;
}
