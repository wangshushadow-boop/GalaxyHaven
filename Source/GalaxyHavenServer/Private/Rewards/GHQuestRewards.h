#pragma once

#include "Journey/GHJourney.h"

class FGHQuestRewards
{
public:
    static void Defeated(AGHTrainingBeast& Beast, const TArray<class AGHPlanetCharacter*>& Players);

private:
    friend class FGHQuestRewardsTest;
    friend class UGHWildlife;
    static bool GrantDefeat(UGHJourney& Session, const struct FGHQuestCatalog& Catalog,
        int32 MonsterId, int32 Encounter, int32 PlayerId, uint64 Seed, bool bWild = false);
};
