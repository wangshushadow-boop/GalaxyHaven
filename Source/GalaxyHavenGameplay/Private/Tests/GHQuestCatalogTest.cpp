#include "Journey/GHQuestCatalog.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Data/GHProgressionRows.h"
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
    FQuestRows Rows;
    if (const auto Error = Rows.Read(); !Error.IsEmpty())
    {
        AddError(Error);
        return false;
    }
    FGHQuestCatalog Catalog;
    if (const auto Error = BuildCatalog(Rows, Catalog); !Error.IsEmpty())
    {
        AddError(Error);
        return false;
    }
    const auto* Default = Catalog.Find(DefaultQuest);
    const auto* Beast = Catalog.FindMonster(DefaultMonster);
    const auto* Table = Catalog.FindTable(7001);
    if (!TestTrue(TEXT("默认委托关联原训练兽和金属表"), Catalog.Version > 0 &&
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
    const auto* Wolf = Catalog.FindMonster(6101);
    const auto* RockWolf = Catalog.FindMonster(6102);
    if (!TestTrue(TEXT("按行为整理野兽目录，各自绑定属性和掉落表"), !Beast->bWild &&
        Catalog.WildMonsterIds.Contains(6101) && Catalog.WildMonsterIds.Contains(6102) &&
        !Catalog.WildMonsterIds.Contains(DefaultMonster) && Wolf && Wolf->bWild && Wolf->Health == 80 &&
        Wolf->Power == 12 && Wolf->RespawnMs == 12000 && Wolf->TableId == 7101 &&
        RockWolf && RockWolf->bWild && RockWolf->Health == 120 && RockWolf->Power == 16 &&
        RockWolf->RespawnMs == 18000 && RockWolf->TableId == 7102)) return false;
    const int32 DefaultVersion = Catalog.Version;
    const int32 Expected = Catalog.Entries.Num() + 1;
    const int32 QuestCount = Rows.Quests.Num(), MonsterCount = Rows.Monsters.Num();
    const int32 TableCount = Rows.Tables.Num(), EntryCount = Rows.Entries.Num();
    if (const auto Error = Rows.Read(true); !Error.IsEmpty())
    {
        AddError(Error);
        return false;
    }
    if (!TestTrue(TEXT("变体表合并"), Rows.Quests.Num() == QuestCount + 1 && Rows.Monsters.Num() == MonsterCount + 1 &&
        Rows.Tables.Num() == TableCount + 1 && Rows.Entries.Num() == EntryCount + 1)) return false;
    auto Disabled = Rows.Quests.Last();
    Disabled.Id = 5092;
    Disabled.Enabled = TEXT("Off");
    Rows.Quests.Add(Disabled);
    auto& Zero = Rows.Entries.AddDefaulted_GetRef();
    Zero.TableId = 7091;
    Zero.SortOrder = 2;
    Zero.Material = TEXT("Wood");
    Zero.Amount = 3;
    Zero.Weight = TEXT("0");
    // 只有一个动态权重，调参时必须校验这个子集。
    Rows.Tables.AddDefaulted_GetRef().Id = 7092;
    auto& Bound = Rows.Entries.AddDefaulted_GetRef();
    Bound.TableId = 7092;
    Bound.SortOrder = 1;
    Bound.Material = TEXT("Stone");
    Bound.Amount = 1;
    Bound.Weight = TEXT("Loot.LootOne");
    if (const auto Error = BuildCatalog(Rows, Catalog); !Error.IsEmpty())
    {
        AddError(Error);
        return false;
    }
    const int32 Version = Catalog.Version;
    Rows.Quests.Swap(0, 1);
    Rows.Tables.Swap(0, 1);
    Rows.Monsters.Swap(0, 1);
    Rows.Entries.Swap(0, 2);
    if (!TestTrue(TEXT("按编号解析前向引用，换行顺序不影响版本"),
        Version != DefaultVersion && BuildCatalog(Rows, Catalog).IsEmpty() && Catalog.Version == Version &&
        Catalog.Find(DefaultQuest) && Catalog.FindMonster(DefaultMonster) && Catalog.FindTable(7001))) return false;
    const auto* Extra = Catalog.Find(5091);
    const auto* Monster = Catalog.FindMonster(6091);
    const auto* Fixed = Catalog.FindTable(7091);
    if (!TestTrue(TEXT("停用委托不可见，零权重行不抽中"), Catalog.Entries.Num() == Expected && !Catalog.Find(5092) &&
        Extra && Extra->MonsterId == 6091 && Monster && Monster->TableId == 7091 &&
        Fixed && Fixed->Draw(0) && Fixed->Draw(0)->Material == Brick && Fixed->Draw(0)->Amount == 2)) return false;

    const auto Invalid = [this, &Rows, &Catalog, Version, Expected](const TCHAR* Field, auto Mutate)
    {
        auto Bad = Rows;
        Mutate(Bad);
        const FString Error = BuildCatalog(Bad, Catalog);
        TestTrue(*FString::Printf(TEXT("拒绝错误配置并保留旧目录 %s"), Field),
            Error.Contains(TEXT("World/")) && Error.Contains(TEXT(".csv ")) && Error.Contains(Field) &&
            Catalog.Version == Version && Catalog.Entries.Num() == Expected && Catalog.Find(5091) && Catalog.FindTable(7091));
    };
    Invalid(TEXT("字段 Id"), [](auto& Bad){ Bad.Tables.Last().Id = 0; });
    Invalid(TEXT("字段 Id"), [](auto& Bad){ Bad.Tables.Last().Id = MIN_int32; });
    Invalid(TEXT("重复"), [](auto& Bad){ Bad.Tables.Last().Id = 5092; });
    Invalid(TEXT("Enabled"), [](auto& Bad){ Bad.Quests[0].Enabled = TEXT("Yes"); });
    Invalid(TEXT("Behavior"), [](auto& Bad){ Bad.Quests[0].Behavior = TEXT("Talk"); });
    Invalid(TEXT("MonsterId"), [](auto& Bad){ Bad.Quests.Last().MonsterId = 9999; });
    Invalid(TEXT("MonsterId"), [](auto& Bad){ Bad.Quests[0].MonsterId = 7001; });
    Invalid(TEXT("MonsterId"), [](auto& Bad){ Bad.Quests[0].MonsterId = 6101; });
    Invalid(TEXT("Target"), [](auto& Bad){ Bad.Quests[0].Target = TEXT("0"); });
    Invalid(TEXT("Reward"), [](auto& Bad){ Bad.Quests[0].Reward = TEXT("Quest.QuestTarget"); });
    Invalid(TEXT("Behavior"), [](auto& Bad){ Bad.Monsters[0].Behavior = TEXT("Unknown"); });
    Invalid(TEXT("Health"), [](auto& Bad)
    {
        for (auto& Row : Bad.Monsters) if (Row.Id == 6101) Row.Health = TEXT("Training.MaxHealth");
    });
    Invalid(TEXT("Behavior"), [](auto& Bad)
    {
        Bad.Monsters.RemoveAll([](const auto& Row){ return Row.Behavior == TEXT("Wild"); });
    });
    Invalid(TEXT("Health"), [](auto& Bad){ Bad.Monsters[0].Health = TEXT("0"); });
    Invalid(TEXT("Power"), [](auto& Bad){ Bad.Monsters[0].Power = TEXT("1.5"); });
    Invalid(TEXT("RespawnMs"), [](auto& Bad){ Bad.Monsters[0].RespawnMs = TEXT("99"); });
    Invalid(TEXT("TableId"), [](auto& Bad){ Bad.Monsters[0].TableId = 5091; });
    Invalid(TEXT("TableId"), [](auto& Bad){ Bad.Entries.Last().TableId = 9999; });
    Invalid(TEXT("Entries"), [](auto& Bad){ Bad.Entries.Pop(); });
    Invalid(TEXT("SortOrder"), [](auto& Bad){ Bad.Entries.Last().SortOrder = 0; });
    Invalid(TEXT("SortOrder"), [](auto& Bad){ Bad.Entries[0].SortOrder = Bad.Entries[1].SortOrder; });
    Invalid(TEXT("Material"), [](auto& Bad){ Bad.Entries.Last().Material = TEXT("Bow"); });
    Invalid(TEXT("Amount"), [EntryCount](auto& Bad){ Bad.Entries[EntryCount + 1].Amount = int32(GH::Debug::Read(nullptr,P::WoodLimit)) + 1; });
    Invalid(TEXT("Weight"), [](auto& Bad){ Bad.Entries.Last().Weight = TEXT("Quest.QuestTarget"); });
    Invalid(TEXT("Weight"), [](auto& Bad){ Bad.Entries.Last().Weight = TEXT("100001"); });
    Invalid(TEXT("TotalWeight"), [EntryCount](auto& Bad){ Bad.Entries[EntryCount].Weight = TEXT("0"); });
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
        TestTrue(TEXT("野外调参只更新绑定的同类定义"), Apply(P::WildHealth, 135) && Apply(P::WildPower, 22) &&
            Apply(P::WildDown, 7000) && Catalog.CaptureValues(World) &&
            Catalog.FindMonster(6101)->Health == 135 && Catalog.FindMonster(6101)->Power == 22 &&
            Catalog.FindMonster(6101)->RespawnMs == 7000 && Catalog.FindMonster(6102)->Health == 120 &&
            Catalog.FindMonster(6102)->Power == 16 && Catalog.FindMonster(6102)->RespawnMs == 18000 &&
            Catalog.FindMonster(DefaultMonster)->Health == 140);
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
