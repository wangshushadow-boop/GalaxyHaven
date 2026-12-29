#pragma once

#include "Shared/GHAction.h"

class AGHPlanetCharacter;
class AGHGalaxyGameState;

namespace GH::Facility
{
    struct FMillSite
    {
        int32 FloorId = 0;
        FTransform Transform;
        TArray<int32> Supports;
    };

    EGHResult SelectMillSite(AGHPlanetCharacter& Player, const AGHGalaxyGameState& State, FMillSite& Site);
}
