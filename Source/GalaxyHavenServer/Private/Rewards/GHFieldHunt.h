#pragma once

#include "Quest/GHQuestCatalog.h"

class AGHPlanetCharacter;
class AGHWildBeast;
class UGHPlayerSession;
class UGHWorldCatalogs;

// 世界持有击败序号和场景规则，每只兽单独持有本次生命的贡献。
class FGHFieldHunt
{
    struct FContribution
    {
        TWeakObjectPtr<AGHPlanetCharacter> Pawn;
        int32 Life;
        int32 Accepted;
        double LastHitTime;
        TWeakObjectPtr<UGHPlayerSession> Session;
        int64 Rescue; // 命中时锁定副本，新队伍不能继承旧伤害。
    };

public:
    struct FEncounter
    {
        int32 Generation = 0;
        TArray<FContribution> Contributions;

        void Open(int32 NewGeneration)
        {
            Generation = NewGeneration;
            Contributions.Reset();
        }
    };

    void Start(const TOptional<FGHFieldHuntRules>& SceneRules);
    void Stop() { Rules.Reset(); }
    bool TracksAssists() const { return Rules.IsSet(); }
    void Record(FEncounter& Encounter, const AGHWildBeast& Beast, AGHPlanetCharacter& Player) const;
    void Prune(FEncounter& Encounter, const AGHWildBeast* Beast, double Now, TOptional<FVector> DefeatPoint = {}) const;
    void Defeated(FEncounter& Encounter, const AGHWildBeast& Beast, AGHPlanetCharacter& Killer,
        double DefeatTime, const UGHWorldCatalogs& Catalogs);

private:
    friend class FGHFieldHuntTest;
    TOptional<FGHFieldHuntRules> Rules;
    int32 DefeatSerial = 0;
    uint64 LootSeed = 0;
};
