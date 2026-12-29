#pragma once

#include "Players/GHPlayerSession.h"
#include "Quest/GHQuestCatalog.h"

class AGHTrainingBeast;

// Encounter 标识单只怪物的生命。Serial 是同一来源内所有受益者共享的击败序号。
struct FDefeatEvent
{
    EGHMonsterSite Site = EGHMonsterSite::None;
    int32 MonsterId = 0;
    int32 Encounter = 0;
    int32 Serial = 0;
};

struct FDefeatEligibility
{
    bool bDrop = false;
    bool bCredit = false;
};

class FGHQuestRewards
{
public:
    static void Defeated(AGHTrainingBeast& Beast, const TArray<class AGHPlanetCharacter*>& Players);

private:
    friend class FGHQuestRewardsTest;
    friend class FGHFieldHunt;
    static bool GrantDefeat(UGHPlayerSession& Session, const FGHQuestCatalog& Catalog,
        const FDefeatEvent& Event, int32 PlayerId, FDefeatEligibility Eligibility, uint64 Seed);
};
