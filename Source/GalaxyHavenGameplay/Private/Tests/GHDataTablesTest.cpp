#include "Data/GHDataTables.h"
#include "Data/GHBusinessDefaults.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Data/GHJourneyRows.h"
#include "Data/GHPlanetRows.h"
#include "Data/GHProgressionRows.h"
#include "Misc/AutomationTest.h"
#include "UObject/UnrealType.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHDataTablesTest, "GalaxyHaven.Data.Tables",
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHDataTablesTest::RunTest(const FString&)
{
    using namespace GH::Data;
    FRegistry Registry;
    RegisterBusiness(Registry);
    RegisterItems(Registry);
    RegisterOffers(Registry);
    RegisterProgression(Registry);
    RegisterPlanets(Registry);
    for (const auto& Entry : Registry.Types)
    {
        const UDataTable* Asset = FindTable(*Entry.Key);
        TestTrue(*Entry.Key, Asset && Asset->GetRowStruct() == Entry.Value && !Asset->GetRowMap().IsEmpty());
        TestNotNull(Entry.Key + TEXT(" 具备字符串备注列"), FindFProperty<FStrProperty>(Entry.Value, TEXT("Comment")));
    }
#if WITH_EDITOR
    // 在候选表中替换掉落表编号，确认整批校验确实看见失效的引用，退出后仍能访问正式表。
    FCandidates Batch;
    for (const auto& Entry : Registry.Types)
        Batch.Add(Entry.Key, TStrongObjectPtr<UDataTable>(FindTable(*Entry.Key)));
    TestTrue(TEXT("整批正式数据通过校验"), ValidateCandidates(Batch).IsEmpty());
    {
        TArray<FGHRegionalDemand> Duplicate{{TEXT("C"), TEXT("Grain"), 3}, {TEXT("C"), TEXT("148"), 4}};
        TGuardValue<TArray<FGHRegionalDemand>> Guard(GetMutableDefault<UGHOfferTuning>()->RegionalDemand, MoveTemp(Duplicate));
        TestTrue(TEXT("导入时拒绝同一材料的重复区域报价"), ValidateCandidates(Batch).Contains(TEXT("重复")));
        TestTrue(TEXT("区域报价错误不影响项目配置及容量校验"),
            ValidateProjectCapacity(TEXT("[Tuning]\nInventory.WoodLimit=4\n")).IsEmpty() &&
            ValidateProjectCapacity(TEXT("[Tuning]\nInventory.WoodLimit=3\n")).Contains(TEXT("Inventory.WoodLimit")));
    }
    // 即使私人工厂能生产相同材料，正式玩家也必须能在公共工位独立完成任务链。
    auto& Recipes = Batch[TEXT("Economy/Recipes")];
    const TStrongObjectPtr<UDataTable> OfficialRecipes(Recipes.Get());
    Recipes.Reset(DuplicateObject<UDataTable>(OfficialRecipes.Get(), GetTransientPackage()));
    auto* PublicSaw = Recipes->FindRow<FGHRecipeRow>(TEXT("SawPlank"), TEXT("公共制板"));
    auto* PrivateSaw = Recipes->FindRow<FGHRecipeRow>(TEXT("SawTimberBatch"), TEXT("私人制板"));
    if (!PublicSaw || !PrivateSaw) return false;
    PublicSaw->Enabled = TEXT("Off");
    TestTrue(TEXT("只剩私人制板时拒绝制造委托"), ValidateCandidates(Batch).Contains(TEXT("公共工位")));
    PrivateSaw->Station = TEXT("Mill");
    TestTrue(TEXT("替换公共配方不绑定原编号"), ValidateCandidates(Batch).IsEmpty());
    PrivateSaw->RequiredQuest = 5015;
    TestTrue(TEXT("工单不可依赖尚待完成的制造委托"), ValidateCandidates(Batch).Contains(TEXT("RequiredQuest")));
    Recipes.Reset(OfficialRecipes.Get());
    // 主星不生成矿洞，资源星和家园仍须按各自的采集规则校验。
    auto& Templates = Batch[TEXT("World/PlanetTemplates")];
    const TStrongObjectPtr<UDataTable> OfficialTemplates(Templates.Get());
    Templates.Reset(DuplicateObject<UDataTable>(OfficialTemplates.Get(), GetTransientPackage()));
    auto* Forest = Templates->FindRow<FGHPlanetTemplateRow>(TEXT("Planet_Forest"), TEXT("资源林"));
    auto* Arid = Templates->FindRow<FGHPlanetTemplateRow>(TEXT("Planet_Arid"), TEXT("干旱家园"));
    auto* Hub = Templates->FindRow<FGHPlanetTemplateRow>(TEXT("Planet_Hub"), TEXT("中央主星"));
    if (!Forest || !Arid || !Hub) return false;
    const auto Wet = *Forest;
    Hub->TreeWood = 1;
    TestTrue(TEXT("主星拒绝采集产出"), ValidateCandidates(Batch).Contains(TEXT("主星")));
    Hub->TreeWood = 0;
    Forest->MinCopper = 0;
    TestTrue(TEXT("资源星必须保留矿洞保障"), ValidateCandidates(Batch).Contains(TEXT("铜矿")));
    *Forest = Wet;
    for (int32 Grade : {-10001, 1200})
    {
        Forest->CopperMaxGrade = Grade;
        TestTrue(TEXT("拒绝越界或与铁矿重叠的阈值"), ValidateCandidates(Batch).Contains(TEXT("CopperMaxGrade")));
    }
    Forest->CopperMaxGrade = Wet.CopperMaxGrade;
    Forest->RainfallMm = 140;
    Forest->RunoffPercent = Forest->RiverThresholdM3 = 0;
    TestTrue(TEXT("拒绝无水系的河岸资源林"), ValidateCandidates(Batch).Contains(TEXT("资源林")));
    *Forest = Wet;
    Forest->TemplateId = TEXT("forest");
    TestTrue(TEXT("资源林模板引用区分大小写"), ValidateCandidates(Batch).Contains(TEXT("资源林")));
    *Forest = Wet;
    Arid->TemplateId = TEXT("arid");
    TestTrue(TEXT("正式家园的可选地貌也区分大小写"), ValidateCandidates(Batch).Contains(TEXT("模板缺失")));
    Templates.Reset(OfficialTemplates.Get());
    TestTrue(TEXT("拒绝后正式星球模板仍然有效"), ValidateCandidates(Batch).IsEmpty());

    // 只改候选基线，引用键的掉落明细保持原样。确认不会混入旧资产，也不会发布被拒绝的值。
    auto& Business = Batch[TEXT("Tuning/Business")];
    auto* Original = Business.Get();
    auto* ZeroLoot = DuplicateObject<UDataTable>(Original, GetTransientPackage());
    for (const auto& Pair : ZeroLoot->GetRowMap())
    {
        auto* Row = ZeroLoot->FindRow<FGHBusinessDefaultRow>(Pair.Key, TEXT("B9"));
        if (Row && Row->Key.StartsWith(TEXT("Loot."))) Row->Value = TEXT("0");
    }
    Business.Reset(ZeroLoot);
    TestTrue(TEXT("拒绝候选权重全零"), ValidateCandidates(Batch).Contains(TEXT("TotalWeight")));
    auto* Costly = DuplicateObject<UDataTable>(Original, GetTransientPackage());
    for (const auto& Pair : Costly->GetRowMap())
    {
        auto* Row = Costly->FindRow<FGHBusinessDefaultRow>(Pair.Key, TEXT("B10"));
        if (Row && Row->Key == TEXT("Crafting.OrderWood")) Row->Value = TEXT("1001");
    }
    Business.Reset(Costly);
    const auto TooMuch = ValidateCandidates(Batch);
    TestTrue(TEXT("按本批业务键解析木材投入，超出容量拒绝整批"),
        TooMuch.Contains(TEXT("RecipeInputs.Quantity")) && TooMuch.Contains(TEXT("Inventory.WoodLimit")));
    Business.Reset(Original);
    TestTrue(TEXT("拒绝后基线保持原值"), ValidateCandidates(Batch).IsEmpty());
    auto* Invalid = NewObject<UDataTable>();
    TestTrue(TEXT("候选表可独立解析"),
        ParseCSV(TEXT("Name,Id,Comment\nNoReference,7777,"), FGHLootTableRow::StaticStruct(), *Invalid).IsEmpty());
    Batch[TEXT("World/LootTables")].Reset(Invalid);
    TestFalse(TEXT("拒绝跨表引用失效的候选批次"), ValidateCandidates(Batch).IsEmpty());
    TestTrue(TEXT("拒绝后正式目录仍然有效"), ValidateProgression().IsEmpty());
#endif
    TestTrue(TEXT("项目上限等于最大单笔用料时可以启动"),
        ValidateProjectCapacity(TEXT("[Tuning]\nInventory.WoodLimit=4\nInventory.MaterialLimit=4\n")).IsEmpty());
    TestTrue(TEXT("项目容量不能小于 CSV 的木材用料"),
        ValidateProjectCapacity(TEXT("[Tuning]\nInventory.WoodLimit=3\n")).Contains(TEXT("Inventory.WoodLimit")));
    TestTrue(TEXT("持久化时核对新箱子费用与容量的组合"),
        ValidateProjectCapacity(TEXT("[Tuning]\nInventory.ChestCost=5\nInventory.WoodLimit=4\n"))
            .Contains(TEXT("Inventory.ChestCost")));
    auto* Parsed = NewObject<UDataTable>();
    if (!TestTrue(TEXT("备注支持中文、逗号和空值"),
        ParseCSV(TEXT("Name,Id,Comment\nLoot,7001,\"训练兽,金属掉落\"\nBlank,7002,"),
            FGHLootTableRow::StaticStruct(), *Parsed).IsEmpty())) return false;
    const auto* Loot = Parsed->FindRow<FGHLootTableRow>(TEXT("Loot"), TEXT("备注"), false);
    const auto* Blank = Parsed->FindRow<FGHLootTableRow>(TEXT("Blank"), TEXT("备注"), false);
    TestTrue(TEXT("保留备注原文"), Loot && Loot->Id == 7001 && Loot->Comment == TEXT("训练兽,金属掉落"));
    TestTrue(TEXT("空备注保留为空字符串"), Blank && Blank->Id == 7002 && Blank->Comment.IsEmpty());
    TestFalse(TEXT("业务字符串仍然必填"),
        ParseCSV(TEXT("Name,Id,Kind,Value,Comment\nCost,4001,,42,消耗"),
            FGHEffectRow::StaticStruct(), *NewObject<UDataTable>()).IsEmpty());
    for (const TCHAR* Text : {
        TEXT("Name,Id,Comment\nLoot,7001,\nloot,7002,"), TEXT("Name,Id,Comment\nLoot,2147483648,"),
        TEXT("Name,Id,Comment\nLoot,70x,"), TEXT("Name,Id,Comment\nLoot,,备注"), TEXT("Name,Id,Comment\nLoot,1,备注,2"),
        TEXT("Wrong,Id,Comment\nLoot,7001,"), TEXT("Name,Index,Comment\nLoot,7001,"), TEXT("Name,Id,Id,Comment\nLoot,1,2,"),
        TEXT("Name,Id\nLoot,7001"), TEXT("Name,Id,Comment\nLoot,7001")})
    {
        TestFalse(Text, ParseCSV(Text, FGHLootTableRow::StaticStruct(), *NewObject<UDataTable>()).IsEmpty());
    }
    return true;
}
#endif
