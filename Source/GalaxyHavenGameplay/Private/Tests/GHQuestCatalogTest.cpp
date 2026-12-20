#include "Journey/GHQuestCatalog.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Debug/GHDebug.h"
#include "Engine/World.h"
#include "Inventory/GHMaterials.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHQuestCatalogTest, "GalaxyHaven.Quests.Catalog",
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHQuestCatalogTest::RunTest(const FString&)
{
    using namespace GH::Quests;
    using namespace GH::Inventory;
    using P = EGHParam;
    auto Rows = GetDefault<UGHQuestSettings>()->Entries;
    FGHQuestCatalog Catalog;
    if (const auto Error = BuildCatalog(Rows, Catalog); !Error.IsEmpty())
    {
        AddError(Error);
        return false;
    }
    const auto* Default = Catalog.Find(DefaultQuest);
    const auto* Beast = Catalog.FindMonster(DefaultMonster);
    const auto* Table = Catalog.FindTable(7001);
    if (!TestTrue(TEXT("默认委托关联原训练兽和金属表"), Catalog.Version > 0 && Catalog.Entries.Num() == 1 &&
        Default && Default->MonsterId == DefaultMonster && Default->Target == 1 && Default->Reward == 100 &&
        Beast && Beast->Health == 120 && Beast->Power == 12 && Beast->RespawnMs == 8000 &&
        Beast->TableId == 7001 && Table && Table->Version > 0 && Table->TotalWeight() == 10)) return false;
    for (uint32 Ticket = 0; Ticket < 10; ++Ticket)
    {
        const auto* Drop = Table->Draw(Ticket);
        TestTrue(TEXT("完整票号区间按原有 6、3、1 比例映射金属"), Drop && Drop->Material == Metal &&
            Drop->Amount == (Ticket < 6 ? 1 : Ticket < 9 ? 2 : 3));
    }
    TestNull(TEXT("票号越界不发奖"), Table->Draw(10));
    const int32 DefaultVersion = Catalog.Version;
    Rows.Add(TEXT("Quest|5091|On|Defeat|巡猎|6091|1|137"));
    Rows.Add(TEXT("Quest|5092|Off|Defeat|试炼|6091|2|211"));
    Rows.Add(TEXT("Monster|6091|Training|巡猎兽|80|5|8000|7091"));
    Rows.Add(TEXT("Loot|7091|Wood=3:0,Brick=2:1"));
    // 只有一个动态权重，调参时必须校验这个子集。
    Rows.Add(TEXT("Loot|7092|Stone=1:Loot.LootOne"));
    if (const auto Error = BuildCatalog(Rows, Catalog); !Error.IsEmpty())
    {
        AddError(Error);
        return false;
    }
    const int32 Version = Catalog.Version;
    Rows.Swap(0, Rows.Num() - 1);
    if (!TestTrue(TEXT("按编号解析前向引用，换行顺序不影响版本"),
        Version != DefaultVersion && BuildCatalog(Rows, Catalog).IsEmpty() && Catalog.Version == Version &&
        Catalog.Find(DefaultQuest) && Catalog.FindMonster(DefaultMonster) && Catalog.FindTable(7001))) return false;
    const auto* Extra = Catalog.Find(5091);
    const auto* Monster = Catalog.FindMonster(6091);
    const auto* Fixed = Catalog.FindTable(7091);
    if (!TestTrue(TEXT("停用委托不可见，零权重行不抽中"), Catalog.Entries.Num() == 2 && !Catalog.Find(5092) &&
        Extra && Extra->MonsterId == 6091 && Monster && Monster->TableId == 7091 &&
        Fixed && Fixed->Draw(0) && Fixed->Draw(0)->Material == Brick && Fixed->Draw(0)->Amount == 2)) return false;

    const auto Invalid = [this, &Rows, &Catalog, Version](const TCHAR* Row, const TCHAR* Field)
    {
        auto Bad = Rows;
        const int32 Index = Bad.Add(Row);
        const FString Error = BuildCatalog(Bad, Catalog);
        TestTrue(*FString::Printf(TEXT("拒绝错误配置并保留旧目录 %s"), Row),
            Error.Contains(FString::Printf(TEXT("GHQuestSettings.Entries[%d] Id="), Index)) && Error.Contains(Field) &&
            Catalog.Version == Version && Catalog.Entries.Num() == 2 && Catalog.Find(5091) && Catalog.FindTable(7091));
    };
    Invalid(TEXT("Loot|0|Metal=1:1"), TEXT("Id"));
    Invalid(TEXT("Loot|2147483648|Metal=1:1"), TEXT("Id"));
    Invalid(TEXT("Loot|5092|Metal=1:1"), TEXT("重复"));
    Invalid(TEXT("Quest|5093|Yes|Defeat|测试|6001|1|7"), TEXT("Enabled"));
    Invalid(TEXT("Quest|5093|On|Talk|测试|6001|1|7"), TEXT("Behavior"));
    Invalid(TEXT("Quest|5093|Off|Defeat|测试|9999|1|7"), TEXT("MonsterId"));
    Invalid(TEXT("Quest|5093|On|Defeat|测试|7001|1|7"), TEXT("MonsterId"));
    Invalid(TEXT("Quest|5093|On|Defeat|测试|6001|0|7"), TEXT("Target"));
    Invalid(TEXT("Quest|5093|On|Defeat|测试|6001|1|Quest.QuestTarget"), TEXT("Reward"));
    Invalid(TEXT("Monster|6092|Wild|测试|30|2|500|7001"), TEXT("Behavior"));
    Invalid(TEXT("Monster|6092|Training|测试|0|2|500|7001"), TEXT("Health"));
    Invalid(TEXT("Monster|6092|Training|测试|30|1.5|500|7001"), TEXT("Power"));
    Invalid(TEXT("Monster|6092|Training|测试|30|2|99|7001"), TEXT("RespawnMs"));
    Invalid(TEXT("Monster|6092|Training|测试|30|2|500|5091"), TEXT("TableId"));
    Invalid(TEXT("Loot|7093|Bow=1:1"), TEXT("Material"));
    Invalid(TEXT("Loot|7093|Wood=11:1"), TEXT("Amount"));
    Invalid(TEXT("Loot|7093|Brick=1:Quest.QuestTarget"), TEXT("Weight"));
    Invalid(TEXT("Loot|7093|Stone=1:100001"), TEXT("Weight"));
    Invalid(TEXT("Loot|7093|Metal=1:0,Metal=2:0"), TEXT("TotalWeight"));
    if (HasAnyErrors()) return false;

    auto* World = UWorld::CreateWorld(EWorldType::Game, false);
    auto* Store = World->GetSubsystem<UGHDebugTuning>();
    if (TestNotNull(TEXT("测试世界调参表"), Store))
    {
        const auto Apply = [Store](P Key, double Value)
        {
            FGHDebugBatch Batch;
            Batch.Base = Store->Revision(Key);
            Batch.Changes.Emplace(Key, Value);
            return Store->Apply(Batch, false).Ok();
        };
        const auto Original = *Catalog.Find(DefaultQuest);
        const int32 TableVersion = Catalog.FindTable(7001)->Version;
        const int32 FixedVersion = Fixed->Version;
        TestTrue(TEXT("目标、奖励、生命、反击和复活按 F10 绑定更新"), Apply(P::QuestTarget, 2) &&
            Apply(P::QuestReward, 125) && Apply(P::TrainHealth, 140) && Apply(P::CounterPower, 21) &&
            Apply(P::TrainDown, 6500) && Catalog.CaptureValues(World) && Catalog.Version != Version &&
            Catalog.Find(DefaultQuest)->Target == 2 && Catalog.Find(DefaultQuest)->Reward == 125 &&
            Catalog.FindMonster(DefaultMonster)->Health == 140 && Catalog.FindMonster(DefaultMonster)->Power == 21 &&
            Catalog.FindMonster(DefaultMonster)->RespawnMs == 6500 && Catalog.FindTable(7001)->Version == TableVersion);
        TestTrue(TEXT("旧单副本和常量定义保持原值"), Original.Target == 1 && Original.Reward == 100 &&
            Extra->Target == 1 && Extra->Reward == 137 && Monster->Health == 80 && Monster->Power == 5 &&
            Monster->RespawnMs == 8000);
        const int32 Changed = Catalog.Version;
        TestTrue(TEXT("调权只改变相关表和目录的版本"), Apply(P::LootTwo, 0) && Catalog.CaptureValues(World) &&
            Catalog.Version != Changed && Catalog.FindTable(7001)->Version != TableVersion &&
            Catalog.FindTable(7001)->TotalWeight() == 7 && Catalog.FindTable(7001)->Draw(6) &&
            Catalog.FindTable(7001)->Draw(6)->Amount == 3 && Fixed->Version == FixedVersion);
        TestFalse(TEXT("有效值未变不重发"), Catalog.CaptureValues(World));
        TArray<double> Values;
        for (const auto& Param : GH::Debug::Definitions()) Values.Add(Store->Get(Param.Id));
        TestTrue(TEXT("当前权重有效"), Catalog.AllowsWeights(Values));
        Values[uint16(P::LootOne)] = 0;
        TestFalse(TEXT("某张表权重归零时拒绝整批"), Catalog.AllowsWeights(Values));
        TestTrue(TEXT("恢复默认值后版本复原"), Catalog.CaptureValues(nullptr) && Catalog.Version == Version);
    }
    World->DestroyWorld(false);
    return true;
}
#endif
