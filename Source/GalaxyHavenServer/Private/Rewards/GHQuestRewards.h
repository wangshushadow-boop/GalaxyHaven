#pragma once

#include "Players/GHPlayerSession.h"
#include "Combat/GHMonsterCatalog.h"
#include "Rewards/GHLootTable.h"

class AGHPlanetCharacter;
class AGHTrainingBeast;
struct FGHActorAuthority;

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
    int32 Accepted = 0; // 命中时的委托数。营地在击败时确定，传 INDEX_NONE。
};

class FGHQuestRewards
{
public:
    static void Defeated(AGHTrainingBeast& Beast, const TArray<FGHActorAuthority>& Players);
    static void Retry(UGHPlayerSession& Session);

private:
    friend class FGHQuestRewardsTest;
    friend class FGHFieldHunt;
    static AGHPlanetCharacter* FindRecipient(const FGHActorAuthority& Source, const UWorld* World);
    static bool Settle(UGHPlayerSession& Session, const FGHLootCatalog& Loot, EGHMonsterSite Site);
    static bool GrantDefeat(UGHPlayerSession& Session, const FGHMonsterCatalog& Monsters, const FGHLootCatalog& Loot,
        const FDefeatEvent& Event, int32 PlayerId, FDefeatEligibility Eligibility, uint64 Seed);
};
