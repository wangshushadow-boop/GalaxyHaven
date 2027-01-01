#pragma once

#include "Shared/GHAction.h"

class AGHPlanetCharacter;
class AGHFieldStation;

namespace GH::Action
{
    void ShowWorkGesture(AGHPlanetCharacter& Player, const AGHFieldStation& Camp, EGHAction Action);
}

namespace GH::Mount
{
    EGHResult HandleRide(AGHPlanetCharacter& Player, EGHAction Action, const AGHFieldStation* Camp);
}
