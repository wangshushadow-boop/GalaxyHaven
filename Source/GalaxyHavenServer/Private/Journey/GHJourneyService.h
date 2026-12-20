#pragma once
#include "Journey/GHJourney.h"

namespace GH::Journey::Server { struct FContext; struct FChange; }

class FGHJourneyService
{
public:
    static EGHResult Decide(UGHJourney& Session, const FGHJourneyRequest& Intent);
    static void Defeated(AGHTrainingBeast& Beast, const TArray<class AGHPlanetCharacter*>& Players);

private:
    friend class FGHQuestRewardsTest;
    friend class UGHWildlife;
    static bool GrantDefeat(UGHJourney& Session, const struct FGHQuestCatalog& Catalog,
        int32 MonsterId, int32 Encounter, int32 PlayerId, uint64 Seed, bool bWild = false);
    static EGHResult Commit(UGHJourney& Session, class UGHInventoryComponent& Inventory,
        const GH::Journey::Server::FContext& Context, GH::Journey::Server::FChange& Change);
};
