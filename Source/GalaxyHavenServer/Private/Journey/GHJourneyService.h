#pragma once
#include "Journey/GHJourney.h"

class FGHJourneyService
{
public:
    static EGHResult Decide(UGHJourney& Session, const FGHJourneyRequest& Intent);
    static void Defeated(AGHTrainingBeast& Beast, const TArray<class AGHPlanetCharacter*>& Players);
};
