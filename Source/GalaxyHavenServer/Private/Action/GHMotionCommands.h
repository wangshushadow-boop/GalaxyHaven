#pragma once

#include "Shared/GHAction.h"

class AGHPlanetCharacter;
class AGHFieldStation;
struct FGHJourneyRequest;
struct FGHMotionIntent;
struct FGHSkillBook;

namespace GH::Action
{
    void ShowWorkGesture(AGHPlanetCharacter& Player, const AGHFieldStation& Camp, EGHAction Action);
}

namespace GH::Combat
{
    EGHResult HandleMelee(AGHPlanetCharacter& Player, const FGHJourneyRequest& Request, AGHFieldStation* Camp);
    EGHResult HandleTraining(AGHPlanetCharacter& Player, EGHAction Action, const FGHMotionIntent& Intent, AGHFieldStation* Camp);
}

namespace GH::Mount
{
    EGHResult HandleRide(AGHPlanetCharacter& Player, EGHAction Action, const AGHFieldStation* Camp);
}

namespace GH::Skills
{
    EGHResult HandleDash(AGHPlanetCharacter& Player, const FGHMotionIntent& Intent,
        int32 SkillId, const FGHSkillBook& Skills);
}
