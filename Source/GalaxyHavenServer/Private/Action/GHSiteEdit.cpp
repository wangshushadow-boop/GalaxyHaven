#include "Action/GHSiteEdit.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Galaxy/GHPlayerIdentity.h"
#include "Home/GHHome.h"
#include "Planet/GHPlanetCharacter.h"

bool FGHSiteEdit::operator()() const
{
    auto* Pawn = GH::Home::AuthorizedPlayer(Author, Right);
    return Pawn && Pawn->Actions().Allows(EGHMotion::Tool);
}

bool FGHSiteEdit::Save(const AGHGalaxyGameState& State) const
{
    return State.Planet().Role() != EGHPlanetRole::Home || GH::Players::CommitCharacter(Author);
}
