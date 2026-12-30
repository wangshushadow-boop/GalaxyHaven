#include "Data/GHProgressionRows.h"
#include "Abilities/GHSkillCatalog.h"
#include "Combat/GHMonsterCatalog.h"
#include "Data/GHCatalogInteger.h"
#include "Data/GHDataTables.h"
#include "Data/GHJourneyRows.h"
#include "Debug/GHDebug.h"
#include "Misc/CommandLine.h"
#include "Rewards/GHLootTable.h"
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
        FGHLootCatalog Loot;
        if (auto Error = Rewards::LoadCatalog(Loot, nullptr); !Error.IsEmpty()) return Error;
        FGHMonsterCatalog Species;
        if (auto Error = Monsters::LoadCatalog(Species, Loot, nullptr); !Error.IsEmpty()) return Error;
        FGHQuestCatalog QuestsOut;
        if (auto Error = Quests::LoadCatalog(QuestsOut, Species, Loot, nullptr); !Error.IsEmpty()) return Error;
        // 检查跨表解锁关系，不依赖运行中的世界和玩家。停用的委托不能阻塞正式成长路线。
        for (const auto& Skill : SkillsOut.Entries)
            if (Skill.RequiredQuest && !QuestsOut.Find(Skill.RequiredQuest))
                return FString::Printf(TEXT("技能 %d 引用无效委托 %d"), Skill.Id, Skill.RequiredQuest);
        TArray<FGHRecipeRow> Recipes;
        if (auto Error = Read(TEXT("Economy/Recipes"), Recipes); !Error.IsEmpty()) return Error;
        for (const auto& Recipe : Recipes)
            if (Recipe.Enabled == TEXT("On") && Recipe.RequiredQuest && !QuestsOut.Find(Recipe.RequiredQuest))
                return FString::Printf(TEXT("配方 %d 引用无效委托 %d"), Recipe.Id, Recipe.RequiredQuest);
        for (const auto& Task : QuestsOut.Entries)
            if (Task.Kind == EGHQuestKind::Craft && !Recipes.ContainsByPredicate([&](const auto& Recipe)
            {
                return Recipe.Enabled == TEXT("On") && Recipe.Kind == TEXT("Work") && Recipe.RequiredQuest != Task.Id &&
                    Inventory::MaterialIndex(Recipe.Product) == Task.Material;
            }))
                return FString::Printf(TEXT("制造委托 %d 缺少可用的加工配方"), Task.Id);
        return {};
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

FString GH::Data::SelectWorldFixture(EWorldFixture& Out)
{
    Out = EWorldFixture::None;
#if WITH_DEV_AUTOMATION_TESTS
    if (UseItemFixture()) Out = EWorldFixture::ItemVariant;
    if (IsRunningDedicatedServer())
    {
        if (FParse::Param(FCommandLine::Get(), TEXT("GHQuestVariantTest")))
        {
            if (Out != EWorldFixture::None) return TEXT("物品和委托测试配置不能同时启用");
            Out = EWorldFixture::QuestVariant;
        }
        if (FParse::Param(FCommandLine::Get(), TEXT("GHGatherQuest")))
        {
            if (Out != EWorldFixture::None) return TEXT("采集委托不能同时启用其他测试配置");
            Out = EWorldFixture::GatherQuest;
        }
        if (FParse::Param(FCommandLine::Get(), TEXT("GHFieldHunt")))
        {
            if (Out != EWorldFixture::None) return TEXT("野外狩猎不能同时启用其他测试配置");
            Out = EWorldFixture::FieldHunt;
        }
    }
#endif
    return {};
}

bool GH::Data::ParseBoundInteger(const FString& Text, EGHParam Key, uint8 Bit, int32& Value, uint8& Bindings)
{
    const auto& Def = Debug::Def(Key);
    if (Text.Equals(Def.Key, ESearchCase::CaseSensitive))
    {
        Bindings |= Bit;
        return true;
    }
    return ParseInteger(Text, int32(Def.Min), int32(Def.Max), Value);
}

FString GH::Quests::FQuestRows::Read(Data::EWorldFixture Fixture)
{
    const TCHAR* Extra = Fixture == Data::EWorldFixture::QuestVariant ? TEXT("QuestVariant/Quests") : nullptr;
    FieldRules.Reset();
#if WITH_DEV_AUTOMATION_TESTS
    if (Fixture == Data::EWorldFixture::ItemVariant)
        return Data::ReadFixture(TEXT("ItemVariant/Quests"), Quests);
    if (Fixture == Data::EWorldFixture::GatherQuest) Extra = TEXT("GatherQuest/Quests");
    if (Fixture == Data::EWorldFixture::FieldHunt)
    {
        Extra = TEXT("FieldHunt/Quests");
        FieldRules = FGHFieldHuntRules{15., 3000.};
    }
#endif
    return Data::Read(TEXT("World/Quests"), Quests, Extra);
}

FString GH::Monsters::ReadRows(TArray<FGHMonsterRow>& Rows, Data::EWorldFixture Fixture)
{
#if WITH_DEV_AUTOMATION_TESTS
    if (Fixture == Data::EWorldFixture::ItemVariant)
        return Data::ReadFixture(TEXT("ItemVariant/Monsters"), Rows);
#endif
    return Data::Read(TEXT("World/Monsters"), Rows,
        Fixture == Data::EWorldFixture::QuestVariant ? TEXT("QuestVariant/Monsters") : nullptr);
}

FString GH::Rewards::FLootRows::Read(Data::EWorldFixture Fixture)
{
#if WITH_DEV_AUTOMATION_TESTS
    if (Fixture == Data::EWorldFixture::ItemVariant)
    {
        if (auto Error = Data::ReadFixture(TEXT("ItemVariant/LootTables"), Tables); !Error.IsEmpty()) return Error;
        return Data::ReadFixture(TEXT("ItemVariant/LootEntries"), Entries);
    }
#endif
    const bool bVariant = Fixture == Data::EWorldFixture::QuestVariant;
    auto Error = Data::Read(TEXT("World/LootTables"), Tables, bVariant ? TEXT("QuestVariant/LootTables") : nullptr);
    if (!Error.IsEmpty()) return Error;
    return Data::Read(TEXT("World/LootEntries"), Entries, bVariant ? TEXT("QuestVariant/LootEntries") : nullptr);
}
