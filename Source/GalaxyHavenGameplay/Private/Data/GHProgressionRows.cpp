#include "Data/GHProgressionRows.h"
#include "Abilities/GHSkillCatalog.h"
#include "Data/GHDataTables.h"
#include "Quest/GHQuestCatalog.h"

namespace GH::Data
{
    void RegisterProgression(FRegistry& Registry)
    {
        Registry.Add<FGHEffectRow>(TEXT("Combat/Effects"));
        Registry.Add<FGHSkillRow>(TEXT("Combat/Skills"));
        Registry.Add<FGHQuestRow>(TEXT("World/Quests"));
        Registry.Add<FGHMonsterRow>(TEXT("World/Monsters"));
        Registry.Add<FGHLootTableRow>(TEXT("World/LootTables"));
        Registry.Add<FGHLootEntryRow>(TEXT("World/LootEntries"));
    }

    FString ValidateProgression()
    {
        FGHSkillCatalog SkillsOut;
        if (auto Error = Skills::LoadCatalog(SkillsOut, nullptr); !Error.IsEmpty()) return Error;
        FGHQuestCatalog QuestsOut;
        return Quests::LoadCatalog(QuestsOut, nullptr);
    }
}

FString GH::Skills::FSkillRows::Read(bool bVariant)
{
    auto Error = Data::Read(TEXT("Combat/Effects"), Effects, bVariant ? TEXT("SkillVariant/Effects") : nullptr);
    if (!Error.IsEmpty()) return Error;
    Error = Data::Read(TEXT("Combat/Skills"), Skills);
#if WITH_DEV_AUTOMATION_TESTS
    if (bVariant && Error.IsEmpty())
    {
        const int32 First = Skills.Num();
        Error = Data::AppendFixture(TEXT("SkillVariant/Skills"), Skills);
        for (int32 I = First; I < Skills.Num(); ++I) Skills[I].bFromFixture = true;
    }
#endif
    return Error;
}

FString GH::Quests::FQuestRows::Read(EFixture Fixture)
{
    const bool bVariant = Fixture == EFixture::QuestVariant;
    const TCHAR* Extra = bVariant ? TEXT("QuestVariant/Quests") : nullptr;
    FieldRules.Reset();
#if WITH_DEV_AUTOMATION_TESTS
    if (Fixture == EFixture::FieldHunt)
    {
        Extra = TEXT("FieldHunt/Quests");
        FieldRules = FGHFieldHuntRules{15., 3000.};
    }
#endif
    auto Error = Data::Read(TEXT("World/Quests"), Quests, Extra);
    if (!Error.IsEmpty()) return Error;
    Error = Data::Read(TEXT("World/Monsters"), Monsters, bVariant ? TEXT("QuestVariant/Monsters") : nullptr);
    if (!Error.IsEmpty()) return Error;
    Error = Data::Read(TEXT("World/LootTables"), Tables, bVariant ? TEXT("QuestVariant/LootTables") : nullptr);
    if (!Error.IsEmpty()) return Error;
    return Data::Read(TEXT("World/LootEntries"), Entries, bVariant ? TEXT("QuestVariant/LootEntries") : nullptr);
}
