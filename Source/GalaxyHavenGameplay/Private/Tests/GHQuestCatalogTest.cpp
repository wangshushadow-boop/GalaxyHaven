#include "Quest/GHQuestCatalog.h"
#include "Quest/GHQuestPlans.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Data/GHProgressionRows.h"
#include "Debug/GHDebug.h"
#include "Engine/World.h"
#include "Inventory/GHMaterials.h"
#include "Journey/GHJourneyPlans.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHQuestCatalogTest, "GalaxyHaven.Quests.Catalog",
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHQuestCatalogTest::RunTest(const FString&)
{
    using namespace GH::Quests;
    using namespace GH::Inventory;
    using P = EGHParam;
    using Site = EGHMonsterSite;
    using Brain = EGHMonsterBrain;
    using Kind = EGHQuestKind;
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
        Default && Default->Kind == Kind::Defeat && Default->MonsterId == DefaultMonster &&
        Default->Target == 1 && Default->Reward == 100 && !Catalog.Find(5191) &&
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
    if (!TestTrue(TEXT("按地点整理野兽目录，两种野兽仍使用原有追击策略"),
        Beast->Site == Site::Camp && Beast->Brain == Brain::Counter &&
        Catalog.WildMonsterIds.Contains(6101) && Catalog.WildMonsterIds.Contains(6102) &&
        !Catalog.WildMonsterIds.Contains(DefaultMonster) && Wolf && Wolf->Site == Site::Field &&
        Wolf->Brain == Brain::Hunter && Wolf->Health == 80 && Wolf->Power == 12 &&
        Wolf->RespawnMs == 12000 && Wolf->TableId == 7101 &&
        RockWolf && RockWolf->Site == Site::Field && RockWolf->Brain == Brain::Hunter &&
        RockWolf->Health == 120 && RockWolf->Power == 16 && RockWolf->RespawnMs == 18000 &&
        RockWolf->TableId == 7102)) return false;
    TestTrue(TEXT("营地无栖息偏好，野兽分别读取开阔地、林地、岸带和高地的权重"),
        !Beast->OpenWeight && !Beast->GroveWeight && !Beast->BankWeight && !Beast->HighlandWeight &&
        Wolf->OpenWeight == 3 && Wolf->GroveWeight == 4 && Wolf->BankWeight == 4 && Wolf->HighlandWeight == 1 &&
        RockWolf->OpenWeight == 2 && RockWolf->GroveWeight == 2 && RockWolf->BankWeight == 1 && RockWolf->HighlandWeight == 5);
    const int32 DefaultVersion = Catalog.Version;
    for (auto Weight : {&FGHMonsterRow::OpenWeight, &FGHMonsterRow::GroveWeight,
        &FGHMonsterRow::BankWeight, &FGHMonsterRow::HighlandWeight})
    {
        auto Variant = Rows;
        for (auto& Row : Variant.Monsters)
            if (Row.Id == Wolf->Id) Row.*Weight = 100;
        FGHQuestCatalog Changed;
        if (!TestTrue(TEXT("单项偏好调至上限只更新目录版本，保留物种和掉落表"),
            BuildCatalog(Variant, Changed).IsEmpty() && Changed.Version != DefaultVersion &&
            !Changed.CaptureValues(nullptr) && Changed.WildMonsterIds == Catalog.WildMonsterIds &&
            Changed.FindTable(Wolf->TableId) && Catalog.FindTable(Wolf->TableId) &&
            Changed.FindTable(Wolf->TableId)->Version == Catalog.FindTable(Wolf->TableId)->Version)) return false;
    }
    {
        FQuestRows FieldRows;
        FGHQuestCatalog Field;
        if (const auto Error = FieldRows.Read(FQuestRows::EFixture::FieldHunt); !Error.IsEmpty())
        {
            AddError(Error);
            return false;
        }
        if (const auto Error = BuildCatalog(FieldRows, Field); !Error.IsEmpty())
        {
            AddError(Error);
            return false;
        }
        const auto* Hunt = Field.Find(5191);
        auto Unconfigured = FieldRows;
        Unconfigured.FieldRules.Reset();
        auto Published = Catalog;
        TestTrue(TEXT("缺少贡献规则时拒绝发布，旧目录仍可用"),
            BuildCatalog(Unconfigured, Published).Contains(TEXT("FieldHunt")) &&
            Published.Version == DefaultVersion && !Published.FieldRules && !Published.Find(5191));
        Unconfigured.FieldRules = FGHFieldHuntRules{15., 0.};
        TestTrue(TEXT("结算距离必须为正"), BuildCatalog(Unconfigured, Published).Contains(TEXT("FieldHunt")) &&
            Published.Version == DefaultVersion);
        if (!TestTrue(TEXT("独立野外委托只追加荒原狼任务"), Hunt && Hunt->Kind == Kind::FieldHunt &&
            Field.FieldRules && Field.FieldRules->CreditSeconds == 15. && Field.FieldRules->CreditRangeCm == 3000. &&
            Hunt->MonsterId == Wolf->Id && Hunt->Target == 2 && Hunt->Reward == 150 && !Field.Find(5091) &&
            Field.Entries.Num() == Catalog.Entries.Num() + 1 && Field.WildMonsterIds == Catalog.WildMonsterIds &&
            Field.Version != DefaultVersion && !Field.CaptureValues(nullptr))) return false;
        FGHQuestProgress Progress;
        auto Offer = *Hunt;
        Offer.Kind = Kind::None;
        TestTrue(TEXT("无类型委托拒绝接取"), GH::Quests::AcceptQuest(Progress, &Offer) == EGHResult::Invalid &&
            Progress.Stage == EGHQuest::Available && Progress.CanSummon());
        TestTrue(TEXT("接取野外委托后不能召唤"), GH::Quests::AcceptQuest(Progress, Hunt) == EGHResult::Success &&
            Progress.Kind == Kind::FieldHunt && !Progress.CanSummon());
        const int32 TableVersion = Field.FindTable(7001)->Version;
        for (auto& Quest : Field.Entries)
            if (Quest.Id == 5191) Quest.Kind = Kind::Defeat;
        TestTrue(TEXT("仅类型变化也更新总版本，不改掉落表或旧单"), Field.CaptureValues(nullptr) &&
            Field.FindTable(7001)->Version == TableVersion && Progress.Kind == Kind::FieldHunt);
        TestTrue(TEXT("营地击杀和其他野兽不推进野外委托"), !GH::Quests::CreditDefeat(Progress, Kind::Defeat, Wolf->Id) &&
            !GH::Quests::CreditDefeat(Progress, Kind::FieldHunt, RockWolf->Id) && Progress.Progress == 0);
        TestTrue(TEXT("按锁定类型完成两次后恢复默认召唤"), GH::Quests::CreditDefeat(Progress, Kind::FieldHunt, Wolf->Id) &&
            !Progress.CanSummon() && GH::Quests::CreditDefeat(Progress, Kind::FieldHunt, Wolf->Id) &&
            Progress.Stage == EGHQuest::Ready && Progress.Progress == 2 && Progress.CanSummon());
    }
    {
        auto Variant = Rows;
        for (auto& Row : Variant.Monsters)
            if (Row.Id == Wolf->Id) Row.Brain = TEXT("CautiousHunter");
        FGHQuestCatalog Changed;
        if (!TestTrue(TEXT("仅换策略也更新目录版本"), BuildCatalog(Variant, Changed).IsEmpty() &&
            Changed.Version != DefaultVersion && !Changed.CaptureValues(nullptr))) return false;
        const auto* Cautious = Changed.FindMonster(Wolf->Id);
        if (!TestTrue(TEXT("策略变化保留生成地点、调参绑定和掉落表版本"),
            Cautious && Cautious->Brain == Brain::CautiousHunter && Cautious->Site == Wolf->Site &&
            Changed.WildMonsterIds == Catalog.WildMonsterIds && Cautious->Bindings == Wolf->Bindings &&
            Cautious->TableId == Wolf->TableId && Changed.FindTable(Wolf->TableId) && Catalog.FindTable(Wolf->TableId) &&
            Changed.FindTable(Wolf->TableId)->Version == Catalog.FindTable(Wolf->TableId)->Version)) return false;
    }
    const int32 Expected = Catalog.Entries.Num() + 1;
    const int32 QuestCount = Rows.Quests.Num(), MonsterCount = Rows.Monsters.Num();
    const int32 TableCount = Rows.Tables.Num(), EntryCount = Rows.Entries.Num();
    if (const auto Error = Rows.Read(FQuestRows::EFixture::QuestVariant); !Error.IsEmpty())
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
        Monster->Site == Site::Camp && Monster->Brain == Brain::Counter &&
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
    Invalid(TEXT("MonsterId"), [](auto& Bad){ Bad.Quests[0].Behavior = TEXT("FieldHunt"); });
    Invalid(TEXT("Target"), [](auto& Bad){ Bad.Quests[0].Target = TEXT("0"); });
    Invalid(TEXT("Reward"), [](auto& Bad){ Bad.Quests[0].Reward = TEXT("Quest.QuestTarget"); });
    Invalid(TEXT("Site"), [](auto& Bad){ Bad.Monsters[0].Site = TEXT("Wild"); });
    Invalid(TEXT("Brain"), [](auto& Bad){ Bad.Monsters[0].Brain = TEXT("Unknown"); });
    Invalid(TEXT("Brain"), [](auto& Bad)
    {
        for (auto& Row : Bad.Monsters) if (Row.Id == DefaultMonster) Row.Brain = TEXT("Hunter");
    });
    Invalid(TEXT("Brain"), [](auto& Bad)
    {
        for (auto& Row : Bad.Monsters) if (Row.Id == 6101) Row.Brain = TEXT("Counter");
    });
    Invalid(TEXT("OpenWeight"), [](auto& Bad)
    {
        for (auto& Row : Bad.Monsters) if (Row.Id == DefaultMonster) Row.OpenWeight = 1;
    });
    Invalid(TEXT("GroveWeight"), [](auto& Bad)
    {
        for (auto& Row : Bad.Monsters) if (Row.Id == 6101) Row.GroveWeight = 0;
    });
    Invalid(TEXT("BankWeight"), [](auto& Bad)
    {
        for (auto& Row : Bad.Monsters) if (Row.Id == 6101) Row.BankWeight = -1;
    });
    Invalid(TEXT("HighlandWeight"), [](auto& Bad)
    {
        for (auto& Row : Bad.Monsters) if (Row.Id == 6101) Row.HighlandWeight = 101;
    });
    Invalid(TEXT("Id=6001"), [](auto& Bad)
    {
        for (auto& Quest : Bad.Quests) if (Quest.MonsterId == DefaultMonster) Quest.MonsterId = 6002;
        Bad.Monsters.RemoveAll([](const auto& Row){ return Row.Id == DefaultMonster; });
    });
    Invalid(TEXT("Health"), [](auto& Bad)
    {
        for (auto& Row : Bad.Monsters) if (Row.Id == 6101) Row.Health = TEXT("Training.MaxHealth");
    });
    Invalid(TEXT("Site=Field"), [](auto& Bad)
    {
        Bad.Monsters.RemoveAll([](const auto& Row){ return Row.Site == TEXT("Field"); });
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
