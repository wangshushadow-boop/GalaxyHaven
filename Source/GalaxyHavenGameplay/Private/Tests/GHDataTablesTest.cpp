#include "Data/GHDataTables.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Data/GHProgressionRows.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHDataTablesTest, "GalaxyHaven.Data.Tables",
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHDataTablesTest::RunTest(const FString&)
{
    using namespace GH::Data;
    FRegistry Registry;
    RegisterItems(Registry);
    RegisterJourney(Registry);
    RegisterProgression(Registry);
    for (const auto& Entry : Registry.Types)
    {
        const UDataTable* Asset = FindTable(*Entry.Key);
        TestTrue(*Entry.Key, Asset && Asset->GetRowStruct() == Entry.Value && !Asset->GetRowMap().IsEmpty());
    }
#if WITH_EDITOR
    // 在候选表中替换掉落表编号，确认整批校验确实看见失效的引用，退出后仍能访问正式表。
    FCandidates Batch;
    for (const auto& Entry : Registry.Types)
        Batch.Add(Entry.Key, TStrongObjectPtr<UDataTable>(FindTable(*Entry.Key)));
    TestTrue(TEXT("整批正式数据通过校验"), ValidateCandidates(Batch).IsEmpty());
    auto* Invalid = NewObject<UDataTable>();
    TestTrue(TEXT("候选表可独立解析"),
        ParseCSV(TEXT("Name,Id\nNoReference,7777"), FGHLootTableRow::StaticStruct(), *Invalid).IsEmpty());
    Batch[TEXT("World/LootTables")].Reset(Invalid);
    TestFalse(TEXT("拒绝跨表引用失效的候选批次"), ValidateCandidates(Batch).IsEmpty());
    TestTrue(TEXT("拒绝后正式目录仍然有效"), ValidateProgression().IsEmpty());
#endif
    auto Parse = [](const TCHAR* Text)
    {
        return ParseCSV(Text, FGHLootTableRow::StaticStruct(), *NewObject<UDataTable>());
    };
    TestTrue(TEXT("CSV 正常行"), Parse(TEXT("Name,Id\nLoot,7001")).IsEmpty());
    for (const TCHAR* Text : {TEXT("Name,Id\nLoot,7001\nloot,7002"), TEXT("Name,Id\nLoot,2147483648"),
        TEXT("Name,Id\nLoot,70x"), TEXT("Name,Id\nLoot,"), TEXT("Name,Id\nLoot,1,2"),
        TEXT("Wrong,Id\nLoot,7001"), TEXT("Name,Index\nLoot,7001"), TEXT("Name,Id,Id\nLoot,1,2")})
    {
        TestFalse(Text, Parse(Text).IsEmpty());
    }
    return true;
}
#endif
