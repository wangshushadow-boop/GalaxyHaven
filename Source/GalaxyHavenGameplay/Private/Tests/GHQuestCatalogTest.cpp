#include "Quest/GHQuestCatalog.h"
#include "Quest/GHQuestPlans.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Combat/GHMonsterCatalog.h"
#include "Data/GHProgressionRows.h"
#include "Rewards/GHLootTable.h"
#include "Debug/GHDebug.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Journey/GHJourneyPlans.h"
#include "Misc/ScopeExit.h"
#include "Inventory/GHMaterials.h"
#include "Inventory/GHInventoryComponent.h"
#include "Inventory/WoodTransfer.h"
#include "Economy/GHTradePlans.h"
#include "Players/GHPlayerSession.h"
#include "Players/GHProgressPlans.h"
#include "Data/GHOfferCatalog.h"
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
    using GH::Monsters::DefaultMonster;
    using EFixture = GH::Data::EWorldFixture;
    FQuestRows Rows;
    TArray<FGHMonsterRow> MonsterRows;
    GH::Rewards::FLootRows LootRows;
    const auto Read = [&](EFixture Fixture)
    {
        if (auto Error = LootRows.Read(Fixture); !Error.IsEmpty()) return Error;
        if (auto Error = GH::Monsters::ReadRows(MonsterRows, Fixture); !Error.IsEmpty()) return Error;
        return Rows.Read(Fixture);
    };
    if (const auto Error = Read(EFixture::None); !Error.IsEmpty())
    {
        AddError(Error);
        return false;
    }
    FGHQuestCatalog Catalog;
    FGHMonsterCatalog Monsters;
    FGHLootCatalog Loot;
    const auto Build = [&]
    {
        if (auto Error = GH::Rewards::BuildCatalog(LootRows, Loot); !Error.IsEmpty()) return Error;
        if (auto Error = GH::Monsters::BuildCatalog(MonsterRows, Monsters, Loot); !Error.IsEmpty()) return Error;
        return BuildCatalog(Rows, Catalog, Monsters, Loot);
    };
    if (const auto Error = Build(); !Error.IsEmpty())
    {
        AddError(Error);
        return false;
    }
    const auto* Default = Catalog.Find(DefaultQuest);
    const auto* Beast = Monsters.Find(DefaultMonster);
    const auto* Table = Loot.Find(7001);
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
    const auto* Wolf = Monsters.Find(6101);
    const auto* RockWolf = Monsters.Find(6102);
    if (!TestTrue(TEXT("按地点整理野兽目录，两种野兽仍使用原有追击策略"),
        Beast->Site == Site::Camp && Beast->Brain == Brain::Counter &&
        Monsters.WildMonsterIds.Contains(6101) && Monsters.WildMonsterIds.Contains(6102) &&
        !Monsters.WildMonsterIds.Contains(DefaultMonster) && Wolf && Wolf->Site == Site::Field &&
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
    const int32 DefaultSpecies = Monsters.Version;
    const int32 DefaultLoot = Loot.Version;
    {
        FGHMonsterCatalog Forest, Ridge;
        const auto Load = [&](const TCHAR* Id, FGHMonsterCatalog& Out)
        {
            return GH::Monsters::BuildCatalog(MonsterRows, Out, Loot, nullptr, Id).IsEmpty();
        };
        if (!TestTrue(TEXT("本星只生成指定野兽，完整定义仍可用于异星查询"),
            Load(TEXT("A2"), Forest) && Load(TEXT("B1"), Ridge) &&
            Forest.WildMonsterIds == TArray<int32>{6101} && Ridge.WildMonsterIds == TArray<int32>{6102} &&
            Forest.Find(6102) && Ridge.Find(6101) && Forest.Version != Ridge.Version &&
            Forest.Version != DefaultSpecies && !Forest.CaptureValues(nullptr))) return false;
        const int32 Before = Ridge.Version;
        TestTrue(TEXT("未知星球拒绝发布并保留原群落"), !Load(TEXT("Missing"), Ridge) &&
            Ridge.Version == Before && Ridge.WildMonsterIds == TArray<int32>{6102});
        auto Missing = MonsterRows;
        Missing.RemoveAll([](const auto& Row){ return Row.Id == 6102; });
        TestTrue(TEXT("导入时也复核其他星球的引用，缺失物种不覆盖原目录"),
            GH::Monsters::BuildCatalog(Missing, Ridge, Loot).Contains(TEXT("B1")) && Ridge.Version == Before);
        TestTrue(TEXT("空列表允许全部野兽"), Forest.ResolveWildMonsterIds() == Monsters.WildMonsterIds);
        TestTrue(TEXT("配置顺序不影响抽样"), Forest.ResolveWildMonsterIds({6102, 6101}) == Monsters.WildMonsterIds);
        for (int32 Invalid : {0, -1, 6001, 6101, MAX_int32})
            TestTrue(TEXT("未知、重复、非正或营地编号均拒绝整个列表"), Forest.ResolveWildMonsterIds({6101, Invalid}).IsEmpty());
    }
    for (auto Weight : {&FGHMonsterRow::OpenWeight, &FGHMonsterRow::GroveWeight,
        &FGHMonsterRow::BankWeight, &FGHMonsterRow::HighlandWeight})
    {
        auto Variant = MonsterRows;
        for (auto& Row : Variant)
            if (Row.Id == Wolf->Id) Row.*Weight = 100;
        FGHMonsterCatalog Changed;
        if (!TestTrue(TEXT("单项偏好调至上限只更新目录版本，保留物种和掉落表"),
            GH::Monsters::BuildCatalog(Variant, Changed, Loot).IsEmpty() && Changed.Version != DefaultSpecies &&
            !Changed.CaptureValues(nullptr) && Changed.WildMonsterIds == Monsters.WildMonsterIds &&
            Catalog.Version == DefaultVersion && Loot.Version == DefaultLoot)) return false;
    }
    {
        FQuestRows FieldRows;
        FGHQuestCatalog Field;
        if (const auto Error = FieldRows.Read(EFixture::FieldHunt); !Error.IsEmpty())
        {
            AddError(Error);
            return false;
        }
        if (const auto Error = BuildCatalog(FieldRows, Field, Monsters, Loot); !Error.IsEmpty())
        {
            AddError(Error);
            return false;
        }
        const auto* Hunt = Field.Find(5191);
        auto Unconfigured = FieldRows;
        Unconfigured.FieldRules.Reset();
        auto Published = Catalog;
        TestTrue(TEXT("缺少贡献规则时拒绝发布，旧目录仍可用"),
            BuildCatalog(Unconfigured, Published, Monsters, Loot).Contains(TEXT("FieldHunt")) &&
            Published.Version == DefaultVersion && !Published.FieldRules && !Published.Find(5191));
        Unconfigured.FieldRules = FGHFieldHuntRules{15., 0.};
        TestTrue(TEXT("结算距离必须为正"), BuildCatalog(Unconfigured, Published, Monsters, Loot).Contains(TEXT("FieldHunt")) &&
            Published.Version == DefaultVersion);
        if (!TestTrue(TEXT("独立野外委托只追加荒原狼任务"), Hunt && Hunt->Kind == Kind::FieldHunt &&
            Field.FieldRules && Field.FieldRules->CreditSeconds == 15. && Field.FieldRules->CreditRangeCm == 3000. &&
            Hunt->MonsterId == Wolf->Id && Hunt->Target == 2 && Hunt->Reward == 150 && !Field.Find(5091) &&
            Field.Entries.Num() == Catalog.Entries.Num() + 1 && Monsters.Version == DefaultSpecies &&
            Field.Version != DefaultVersion && !Field.CaptureValues(nullptr))) return false;
        FGHQuestLog Progress;
        TestTrue(TEXT("野外贡献同时包含时限和距离边界，超时、越界或换代失效"),
            Field.FieldRules->HasCredit(2, 2, 3., 18., 9000000.) &&
            !Field.FieldRules->HasCredit(2, 2, 3., 18.001, 0.) &&
            !Field.FieldRules->HasCredit(2, 2, 3., 18., 9000001.) &&
            !Field.FieldRules->HasCredit(2, 3, 3., 18., 0.));
        auto Offer = *Hunt;
        Offer.Kind = Kind::None;
        TestTrue(TEXT("无类型委托拒绝接取"), GH::Quests::AcceptQuest(Progress, &Offer) == EGHResult::Invalid &&
            Progress.Get(5191).Stage == EGHQuest::Available && Progress.CanSummon());
        TestTrue(TEXT("接取野外委托后不能召唤"), GH::Quests::AcceptQuest(Progress, Hunt) == EGHResult::Success &&
            Progress.Get(5191).Kind == Kind::FieldHunt && !Progress.CanSummon());
        const int32 TableVersion = Loot.Find(7001)->Version;
        for (auto& Quest : Field.Entries)
            if (Quest.Id == 5191) Quest.Kind = Kind::Defeat;
        TestTrue(TEXT("仅类型变化也更新委托版本，不改掉落表或旧单"), Field.CaptureValues(nullptr) &&
            Loot.Find(7001)->Version == TableVersion && Progress.Get(5191).Kind == Kind::FieldHunt);
        TestTrue(TEXT("营地击杀和其他野兽不推进野外委托"), !GH::Quests::CreditDefeat(Progress, Kind::Defeat, Wolf->Id) &&
            !GH::Quests::CreditDefeat(Progress, Kind::FieldHunt, RockWolf->Id) && Progress.Get(5191).Progress == 0);
        TestTrue(TEXT("按锁定类型完成两次后恢复默认召唤"), GH::Quests::CreditDefeat(Progress, Kind::FieldHunt, Wolf->Id) &&
            !Progress.CanSummon() && GH::Quests::CreditDefeat(Progress, Kind::FieldHunt, Wolf->Id) &&
            Progress.Get(5191).Stage == EGHQuest::Ready && Progress.Get(5191).Progress == 2 && Progress.CanSummon());
    }
    {
        auto Variant = MonsterRows;
        for (auto& Row : Variant)
            if (Row.Id == Wolf->Id) Row.Brain = TEXT("CautiousHunter");
        FGHMonsterCatalog Changed;
        if (!TestTrue(TEXT("仅换策略也更新目录版本"), GH::Monsters::BuildCatalog(Variant, Changed, Loot).IsEmpty() &&
            Changed.Version != DefaultSpecies && !Changed.CaptureValues(nullptr))) return false;
        const auto* Cautious = Changed.Find(Wolf->Id);
        if (!TestTrue(TEXT("策略变化保留生成地点、调参绑定和掉落表版本"),
            Cautious && Cautious->Brain == Brain::CautiousHunter && Cautious->Site == Wolf->Site &&
            Changed.WildMonsterIds == Monsters.WildMonsterIds && Cautious->Bindings == Wolf->Bindings &&
            Cautious->TableId == Wolf->TableId && Catalog.Version == DefaultVersion && Loot.Version == DefaultLoot)) return false;
    }
    {
        FQuestRows GatherRows;
        FGHQuestCatalog Offers;
        const auto Publish = [&]{ return BuildCatalog(GatherRows, Offers, Monsters, Loot); };
        if (!TestTrue(TEXT("启用采集委托仅追加一份委托"),
            GatherRows.Read(EFixture::GatherQuest).IsEmpty() && Publish().IsEmpty() && !Catalog.Find(5291) &&
            Offers.Entries.Num() == Catalog.Entries.Num() + 1 && Offers.Version != DefaultVersion)) return false;
        const auto* Offer = Offers.Find(5291);
        FGHQuestLog Task;
        FGHWallet Purse;
        if (!TestTrue(TEXT("接单锁定金属、数量、奖励和当前库存修订，不占用召唤目标"),
            Offer && Offer->Kind == Kind::Gather && Offer->Material == Metal && !Offer->MonsterId &&
            Offer->Target == 5 && Offer->Reward == 75 && AcceptQuest(Task, Offer) == EGHResult::Invalid &&
            AcceptQuest(Task, Offer, 10) == EGHResult::Success && Task.Get(5291).LastGatherOperation == 10 &&
            Task.CanSummon() && !Task.CampHunt())) return false;
        FAmounts Amounts{};
        Amounts[Wood] = 2;
        const auto Gather = [&](int32 Operation){ return CreditGather(Task, Amounts, Operation, EGHPlanetRole::TestHome); };
        TestTrue(TEXT("击杀和其他材料均不推进采集"), !CreditDefeat(Task, Kind::Defeat, DefaultMonster) &&
            !Gather(11) && !Task.Get(5291).Progress && Task.Get(5291).LastGatherOperation == 10);
        Amounts[Metal] = -1;
        TestTrue(TEXT("非正收益无效"), !Gather(11) && Task.Get(5291).LastGatherOperation == 10);
        Amounts[Metal] = 3;
        TestTrue(TEXT("只记本次入包的目标数量，拒绝接单前、重复和过期操作"),
            !Gather(-1) && !Gather(10) && Gather(12) && !Gather(12) && !Gather(11) &&
            Task.Get(5291).Progress == 3 && Task.Get(5291).LastGatherOperation == 12 && GH::Players::TurnIn(Task, 5291, Purse) == EGHResult::NotReady);
        auto& Row = GatherRows.Quests.Last();
        const int32 MetalVersion = Offers.Version;
        Row.Material = TEXT("Wood");
        TestTrue(TEXT("单改材料更新目录版本"), Publish().IsEmpty() && Offers.Version != MetalVersion);
        Row.Material = TEXT("Plank");
        TestTrue(TEXT("不能指定无法采集的加工品"), Publish().Contains(TEXT("Material")));
        Row.Material = TEXT("Metal");
        Row.MonsterId = DefaultMonster;
        TestTrue(TEXT("采集不能同时指定怪物"), Publish().Contains(TEXT("MonsterId")));
        Row.MonsterId = 0;
        Row.Enabled = TEXT("Off");
        TestTrue(TEXT("停用恢复默认目录，已接目标不变"), Publish().IsEmpty() && !Offers.Find(5291) &&
            Offers.Version == DefaultVersion && Task.Get(5291).Material == Metal && Task.Get(5291).Progress == 3);
        TestTrue(TEXT("进度封顶，报酬只能领取一次"), Gather(14) &&
            Task.Get(5291).Stage == EGHQuest::Ready && Task.Get(5291).Progress == 5 && !Gather(15) &&
            GH::Players::TurnIn(Task, 5291, Purse) == EGHResult::Success && GH::Players::TurnIn(Task, 5291, Purse) == EGHResult::Already &&
            Purse.Balance == 75 && CheckAcceptQuest(Task, 5291) == EGHResult::Already);
    }
    {
        using R = EGHResult;
        using GH::Players::TurnIn;
        auto Variants = Rows;
        auto* Contract = Variants.Quests.FindByPredicate([](const auto& Q){ return Q.Id == 5011; });
        FGHQuestCatalog Changed;
        const auto Publish = [&]{ return BuildCatalog(Variants, Changed, Monsters, Loot); };
        const auto* Offer = Catalog.Find(5011);
        if (!TestTrue(TEXT("货运绑定初林、铜丘、三块板与二十四星币"), Contract && Offer && Offer->Kind == Kind::Freight &&
            Offer->Origin == TEXT("A1") && Offer->Destination == TEXT("B1") && Offer->Material == Plank &&
            Offer->Target == 3 && Offer->Reward == 24)) return false;
        for (const auto* Home : {TEXT("H1"), TEXT("H2"), TEXT("H3")})
        {
            Contract->Destination = Home;
            TestTrue(TEXT("测试及私人家园不能进入公共货运目录"), Publish().Contains(TEXT("Destination")));
        }
        Contract->Destination = TEXT("A2");
        TestTrue(TEXT("只改终点使旧报价失效"), Publish().IsEmpty() && Changed.Version != DefaultVersion);
        Contract->Enabled = TEXT("Off");
        TestTrue(TEXT("可下架新单"), Publish().IsEmpty() && !Changed.Find(Offer->Id));

        FGHJournal J;
        auto& Log = J.Quest;
        FGHInventorySnapshot Bag;
        FAmounts Initial{};
        Initial[Plank] = 2;
        Bag.Layout.Initialize(Initial);
        Bag.Revision = 1;
        const auto Load = [&](const TCHAR* At){ return LoadFreight(J, *Offer, At, Bag, Log); };
        if (!TestTrue(TEXT("缺料、异地和绕过装货均不接单"),
            Load(TEXT("A1")) == R::Missing && Load(TEXT("C")) == R::Blocked && AcceptQuest(Log, Offer) == R::Invalid &&
            Log.Entries.IsEmpty() && Bag.Revision == 1 && Bag.Quantity(Plank) == 2)) return false;
        if (!TestTrue(TEXT("装货从四块扣到一块，重复装货不生效"), Bag.PlanMaterials(Initial) == EChange::Success &&
            Load(TEXT("A1")) == R::Success && Load(TEXT("A1")) == R::Already && Log.ReservedRevisions() == 1 &&
            Log.Get(5011).Stage == EGHQuest::Ready && Bag.Quantity(Plank) == 1 && Bag.Revision == 3)) return false;
        auto Duplicate = Log;
        Duplicate.Entries.Add(Log.Entries[0]);
        TestTrue(TEXT("存档拒绝重复货单"), Log.Valid(Bag.Revision) && !Duplicate.Valid(Bag.Revision));
        TestTrue(TEXT("中转不收货，目的地开放时不退货"),
            TurnIn(Log, 5011, J.Wallet, TEXT("C")) == R::Blocked && !J.Wallet.Balance &&
            ReturnFreight(Log, 5011, TEXT("C"), Bag) == R::Blocked);
        auto Refund = Log;
        J.Wallet.Balance = MAX_int64;
        TestTrue(TEXT("余额已满时仍可重试"), TurnIn(Log, 5011, J.Wallet, TEXT("B1")) == R::WalletLimit &&
            Log.Get(5011).Stage == EGHQuest::Ready);
        J.Wallet.Balance = 0;
        TestTrue(TEXT("下架后仍只按已接快照结算一次"), TurnIn(Log, 5011, J.Wallet, TEXT("B1")) == R::Success &&
            TurnIn(Log, 5011, J.Wallet, TEXT("B1")) == R::Already && J.Wallet.Balance == 24 &&
            Log.Completed(5011) && !Log.ReservedRevisions() && Bag.Quantity(Plank) == 1);

        Refund.Entries[0].Destination = TEXT("Closed");
        Bag.MaterialLimit = 3;
        TestTrue(TEXT("终点关闭，只有主星准退，满包保留整单"),
            TurnIn(Refund, 5011, J.Wallet, TEXT("C")) == R::Blocked &&
            ReturnFreight(Refund, 5011, TEXT("A1"), Bag) == R::Blocked &&
            ReturnFreight(Refund, 5011, TEXT("C"), Bag) == R::NoRoom &&
            Refund.Get(5011).ReturnDue() && Bag.Quantity(Plank) == 1);
        Bag.MaterialLimit = 4;
        TestTrue(TEXT("退货后不算履约，不可领奖、重接或再次退货"),
            ReturnFreight(Refund, 5011, TEXT("C"), Bag) == R::Success &&
            ReturnFreight(Refund, 5011, TEXT("C"), Bag) == R::Already &&
            TurnIn(Refund, 5011, J.Wallet, TEXT("B1")) == R::Already && CheckAcceptQuest(Refund, 5011) == R::Already &&
            Refund.Valid(Bag.Revision) && !Refund.Completed(5011) && !Refund.ReservedRevisions() && Bag.Quantity(Plank) == 4 && J.Wallet.Balance == 24);
    }
    const int32 Expected = Catalog.Entries.Num() + 1;
    const int32 QuestCount = Rows.Quests.Num(), MonsterCount = MonsterRows.Num();
    const int32 TableCount = LootRows.Tables.Num(), EntryCount = LootRows.Entries.Num();
    if (const auto Error = Read(EFixture::QuestVariant); !Error.IsEmpty())
    {
        AddError(Error);
        return false;
    }
    if (!TestTrue(TEXT("变体表合并"), Rows.Quests.Num() == QuestCount + 1 && MonsterRows.Num() == MonsterCount + 1 &&
        LootRows.Tables.Num() == TableCount + 1 && LootRows.Entries.Num() == EntryCount + 1)) return false;
    auto Disabled = Rows.Quests.Last();
    Disabled.Id = 5092;
    Disabled.Enabled = TEXT("Off");
    Rows.Quests.Add(Disabled);
    auto& Zero = LootRows.Entries.AddDefaulted_GetRef();
    Zero.TableId = 7091;
    Zero.SortOrder = 2;
    Zero.Material = TEXT("Wood");
    Zero.Amount = 3;
    Zero.Weight = TEXT("0");
    // 只有一个动态权重，调参时必须校验这个子集。
    LootRows.Tables.AddDefaulted_GetRef().Id = 7092;
    auto& Bound = LootRows.Entries.AddDefaulted_GetRef();
    Bound.TableId = 7092;
    Bound.SortOrder = 1;
    Bound.Material = TEXT("Stone");
    Bound.Amount = 1;
    Bound.Weight = TEXT("Loot.LootOne");
    if (const auto Error = Build(); !Error.IsEmpty())
    {
        AddError(Error);
        return false;
    }
    const int32 Version = Catalog.Version;
    const int32 SpeciesVersion = Monsters.Version;
    const int32 LootVersion = Loot.Version;
    Rows.Quests.Swap(0, 1);
    LootRows.Tables.Swap(0, 1);
    MonsterRows.Swap(0, 1);
    LootRows.Entries.Swap(0, 2);
    if (!TestTrue(TEXT("按编号解析前向引用，换行顺序不影响版本"),
        Version != DefaultVersion && LootVersion != DefaultLoot && SpeciesVersion != DefaultSpecies &&
        Build().IsEmpty() && Catalog.Version == Version && Monsters.Version == SpeciesVersion && Loot.Version == LootVersion &&
        Catalog.Find(DefaultQuest) && Monsters.Find(DefaultMonster) && Loot.Find(7001))) return false;
    const auto* Extra = Catalog.Find(5091);
    const auto* Monster = Monsters.Find(6091);
    const auto* Fixed = Loot.Find(7091);
    if (!TestTrue(TEXT("停用委托不可见，零权重行不抽中"), Catalog.Entries.Num() == Expected && !Catalog.Find(5092) &&
        Extra && Extra->MonsterId == 6091 && Monster && Monster->TableId == 7091 &&
        Monster->Site == Site::Camp && Monster->Brain == Brain::Counter &&
        Fixed && Fixed->Draw(0) && Fixed->Draw(0)->Material == Brick && Fixed->Draw(0)->Amount == 2)) return false;

    const auto Rejected = [&](const TCHAR* Field, const FString& Error)
    {
        TestTrue(*FString::Printf(TEXT("拒绝错误配置并保留旧目录 %s"), Field),
            Error.Contains(TEXT("World/")) && Error.Contains(TEXT(".csv ")) && Error.Contains(Field) &&
            Catalog.Version == Version && Catalog.Entries.Num() == Expected && Catalog.Find(5091) == Extra &&
            Monsters.Version == SpeciesVersion && Monsters.Find(6091) == Monster &&
            Loot.Version == LootVersion && Loot.Find(7091) == Fixed);
    };
    const auto BadQuest = [&](const TCHAR* Field, auto Mutate)
    {
        auto Bad = Rows;
        Mutate(Bad);
        Rejected(Field, BuildCatalog(Bad, Catalog, Monsters, Loot));
    };
    const auto BadMonster = [&](const TCHAR* Field, auto Mutate)
    {
        auto Bad = MonsterRows;
        Mutate(Bad);
        Rejected(Field, GH::Monsters::BuildCatalog(Bad, Monsters, Loot));
    };
    const auto BadLoot = [&](const TCHAR* Field, auto Mutate)
    {
        auto Bad = LootRows;
        Mutate(Bad);
        Rejected(Field, GH::Rewards::BuildCatalog(Bad, Loot));
    };
    BadLoot(TEXT("字段 Id"), [](auto& Bad){ Bad.Tables.Last().Id = 0; });
    BadLoot(TEXT("字段 Id"), [](auto& Bad){ Bad.Tables.Last().Id = MIN_int32; });
    BadLoot(TEXT("重复"), [](auto& Bad){ Bad.Tables.Last().Id = 7001; });
    BadQuest(TEXT("重复"), [](auto& Bad){ Bad.Quests.Last().Id = 7092; });
    BadQuest(TEXT("重复"), [](auto& Bad){ Bad.Quests.Last().Id = 6091; });
    BadMonster(TEXT("重复"), [](auto& Bad){ Bad.Last().Id = 7092; });
    BadQuest(TEXT("Prerequisite"), [](auto& Bad){ Bad.Quests[0].Prerequisite = 9999; });
    BadQuest(TEXT("Prerequisite"), [](auto& Bad)
    {
        Bad.Quests[0].Prerequisite = Bad.Quests[1].Id;
        Bad.Quests[1].Prerequisite = Bad.Quests[0].Id;
    });
    BadQuest(TEXT("Enabled"), [](auto& Bad){ Bad.Quests[0].Enabled = TEXT("Yes"); });
    BadQuest(TEXT("Behavior"), [](auto& Bad){ Bad.Quests[0].Behavior = TEXT("Talk"); });
    BadQuest(TEXT("Material"), [](auto& Bad){ Bad.Quests[0].Material = TEXT("Wood"); });
    BadQuest(TEXT("MonsterId"), [](auto& Bad){ Bad.Quests.Last().MonsterId = 9999; });
    BadQuest(TEXT("MonsterId"), [](auto& Bad){ Bad.Quests[0].MonsterId = 7001; });
    BadQuest(TEXT("MonsterId"), [](auto& Bad){ Bad.Quests[0].MonsterId = 6101; });
    BadQuest(TEXT("MonsterId"), [](auto& Bad){ Bad.Quests[0].Behavior = TEXT("FieldHunt"); });
    BadQuest(TEXT("Target"), [](auto& Bad){ Bad.Quests[0].Target = TEXT("0"); });
    BadQuest(TEXT("Reward"), [](auto& Bad){ Bad.Quests[0].Reward = TEXT("Quest.QuestTarget"); });
    BadMonster(TEXT("Site"), [](auto& Bad){ Bad[0].Site = TEXT("Wild"); });
    BadMonster(TEXT("Brain"), [](auto& Bad){ Bad[0].Brain = TEXT("Unknown"); });
    BadMonster(TEXT("Brain"), [](auto& Bad)
    {
        for (auto& Row : Bad) if (Row.Id == DefaultMonster) Row.Brain = TEXT("Hunter");
    });
    BadMonster(TEXT("Brain"), [](auto& Bad)
    {
        for (auto& Row : Bad) if (Row.Id == 6101) Row.Brain = TEXT("Counter");
    });
    BadMonster(TEXT("OpenWeight"), [](auto& Bad)
    {
        for (auto& Row : Bad) if (Row.Id == DefaultMonster) Row.OpenWeight = 1;
    });
    BadMonster(TEXT("GroveWeight"), [](auto& Bad)
    {
        for (auto& Row : Bad) if (Row.Id == 6101) Row.GroveWeight = 0;
    });
    BadMonster(TEXT("BankWeight"), [](auto& Bad)
    {
        for (auto& Row : Bad) if (Row.Id == 6101) Row.BankWeight = -1;
    });
    BadMonster(TEXT("HighlandWeight"), [](auto& Bad)
    {
        for (auto& Row : Bad) if (Row.Id == 6101) Row.HighlandWeight = 101;
    });
    BadMonster(TEXT("Id=6001"), [](auto& Bad)
    {
        Bad.RemoveAll([](const auto& Row){ return Row.Id == DefaultMonster; });
    });
    BadMonster(TEXT("Health"), [](auto& Bad)
    {
        for (auto& Row : Bad) if (Row.Id == 6101) Row.Health = TEXT("Training.MaxHealth");
    });
    BadMonster(TEXT("Site=Field"), [](auto& Bad)
    {
        Bad.RemoveAll([](const auto& Row){ return Row.Site == TEXT("Field"); });
    });
    BadMonster(TEXT("Health"), [](auto& Bad){ Bad[0].Health = TEXT("0"); });
    BadMonster(TEXT("Power"), [](auto& Bad){ Bad[0].Power = TEXT("1.5"); });
    BadMonster(TEXT("RespawnMs"), [](auto& Bad){ Bad[0].RespawnMs = TEXT("99"); });
    BadMonster(TEXT("TableId"), [](auto& Bad){ Bad[0].TableId = 5091; });
    BadLoot(TEXT("TableId"), [](auto& Bad){ Bad.Entries.Last().TableId = 9999; });
    BadLoot(TEXT("Entries"), [](auto& Bad){ Bad.Entries.Pop(); });
    BadLoot(TEXT("SortOrder"), [](auto& Bad){ Bad.Entries.Last().SortOrder = 0; });
    BadLoot(TEXT("SortOrder"), [](auto& Bad){ Bad.Entries[0].SortOrder = Bad.Entries[1].SortOrder; });
    BadLoot(TEXT("Material"), [](auto& Bad){ Bad.Entries.Last().Material = TEXT("Bow"); });
    BadLoot(TEXT("Material"), [](auto& Bad){ Bad.Entries.Last().Material = TEXT("41"); });
    BadLoot(TEXT("Amount"), [EntryCount](auto& Bad){ Bad.Entries[EntryCount + 1].Amount = int32(GH::Debug::Read(nullptr,P::WoodLimit)) + 1; });
    BadLoot(TEXT("Weight"), [](auto& Bad){ Bad.Entries.Last().Weight = TEXT("Quest.QuestTarget"); });
    BadLoot(TEXT("Weight"), [](auto& Bad){ Bad.Entries.Last().Weight = TEXT("100001"); });
    BadLoot(TEXT("TotalWeight"), [EntryCount](auto& Bad){ Bad.Entries[EntryCount].Weight = TEXT("0"); });
    if (HasAnyErrors()) return false;

    auto* World = UWorld::CreateWorld(EWorldType::Game, false);
    ON_SCOPE_EXIT { World->DestroyWorld(false); };
    auto* Game = World->SpawnActor<AGHGalaxyGameState>();
    auto* Live = Game ? Game->FindComponentByClass<UGHWorldCatalogs>() : nullptr;
    if (!TestNotNull(TEXT("独立测试世界目录"), Live)) return false;
    World->SetGameState(Game);
    Live->Publish(TEXT("C"));
    {
        using Role = EGHPlanetRole;
        using Action = EGHAction;
        using R = EGHResult;
        using GH::Journey::StationAllows;
        const auto* Guide = Live->Quests().Find(FirstVoyage);
        if (!TestTrue(TEXT("首航使用正式采木委托"), Guide && Guide->Kind == Kind::Gather &&
            Guide->Material == Wood && Guide->Target == 5 && Guide->Reward == 10)) return false;
        for (auto Command : {Action::Accept, Action::TurnIn})
            TestTrue(TEXT("首航仅在主星接交"), StationAllows(Role::Hub, Command, FirstVoyage) &&
                !StationAllows(Role::Resource, Command, FirstVoyage) && !StationAllows(Role::TestHome, Command, FirstVoyage));
        TestTrue(TEXT("大厅教学，资源星训练，公共站不产木或开放私人占地"),
            StationAllows(Role::Hub, Action::Learn) && !StationAllows(Role::Resource, Action::Learn) &&
            !StationAllows(Role::Hub, Action::Hunt) && StationAllows(Role::Resource, Action::Hunt) &&
            !StationAllows(Role::Hub, Action::Harvest) && !StationAllows(Role::Resource, Action::Harvest) &&
            !StationAllows(Role::Resource, Action::BuildMill) && StationAllows(Role::TestHome, Action::BuildMill));
        TestTrue(TEXT("正式家园保留生产与建造，不能调试采集、召怪或教学"),
            StationAllows(Role::Home, Action::BuildMill) && StationAllows(Role::Home, Action::StockCraft) &&
            !StationAllows(Role::Home, Action::Harvest) && !StationAllows(Role::Home, Action::Mine) &&
            !StationAllows(Role::Home, Action::Hunt) && !StationAllows(Role::Home, Action::Learn));

        FGHJournal Journal;
        FGHInventorySnapshot Bag;
        FAmounts WoodBatch{};
        WoodBatch[Wood] = InitialBag;
        Bag.Layout.Initialize(WoodBatch);
        Bag.Revision = 1;
        auto& Task = Journal.Quest;
        if (!TestTrue(TEXT("初始库存不作进度，非资源星不记账"),
            GH::Players::PlanAcceptance(Journal, Guide, &Bag, &Task) == R::Success &&
            !CreditGather(Task, WoodBatch, 2, Role::Hub) && !CreditGather(Task, WoodBatch, 2, Role::TestHome) &&
            !Task.Get(FirstVoyage).Progress && Bag.Quantity(Wood) == 5)) return false;
        FGHQuestLog CopperTrip = Task;
        FAmounts Partial{};
        Partial[Wood] = 3;
        TestTrue(TEXT("铜丘需两次真实采木，重复回执不计，进度封顶"),
            CreditGather(CopperTrip, Partial, 2, Role::Resource) && !CreditGather(CopperTrip, Partial, 2, Role::Resource) &&
            CopperTrip.Get(FirstVoyage).Progress == 3 && CreditGather(CopperTrip, Partial, 3, Role::Resource) &&
            CopperTrip.Get(FirstVoyage).Progress == 5);
        if (!TestTrue(TEXT("采木入包、交单不扣材料和重复交单不发奖"),
            Bag.PlanMaterials(WoodBatch, EGrant::Gather) == EChange::Success &&
            CreditGather(Task, WoodBatch, Bag.Revision, Role::Resource) &&
            GH::Players::TurnIn(Task, FirstVoyage, Journal.Wallet) == R::Success &&
            GH::Players::TurnIn(Task, FirstVoyage, Journal.Wallet) == R::Already &&
            Bag.Quantity(Wood) == 10 && Journal.Wallet.Balance == 10)) return false;
        const auto* Dash = Live->Skills().Find(GH::Skills::DefaultDash);
        const auto* Sale = Live->Offers().Shops.Find(1002);
        TestTrue(TEXT("学疾步再出售一批木材，最终剩 8 木和 4 星币"),
            Dash && Sale && GH::Players::Learn(Journal.Skills, Journal.Wallet, Dash, Journal.Quest) == R::Success &&
            GH::Players::Learn(Journal.Skills, Journal.Wallet, Dash, Journal.Quest) == R::Already && !Journal.Wallet.Balance &&
            GH::Economy::Exchange(Sale, Bag, Journal.Wallet.Balance, World) == R::Success &&
            Bag.Quantity(Wood) == 8 && Journal.Wallet.Balance == 4 && Journal.Skills.Knows(Dash->Id));
    }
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
        const int32 TableVersion = Loot.Find(7001)->Version;
        const int32 FixedVersion = Fixed->Version;
        TestTrue(TEXT("目标、奖励、生命、反击和复活按 F10 绑定更新"), Apply(P::QuestTarget, 2) &&
            Apply(P::QuestReward, 125) && Apply(P::TrainHealth, 140) && Apply(P::CounterPower, 21) &&
            Apply(P::TrainDown, 6500) && Catalog.CaptureValues(World) && Monsters.CaptureValues(World) &&
            Catalog.Version != Version && Monsters.Version != SpeciesVersion && Loot.Version == LootVersion &&
            Catalog.Find(DefaultQuest)->Target == 2 && Catalog.Find(DefaultQuest)->Reward == 125 &&
            Monsters.Find(DefaultMonster)->Health == 140 && Monsters.Find(DefaultMonster)->Power == 21 &&
            Monsters.Find(DefaultMonster)->RespawnMs == 6500 && Loot.Find(7001)->Version == TableVersion);
        TestTrue(TEXT("旧单副本和常量定义保持原值"), Original.Target == 1 && Original.Reward == 100 &&
            Extra->Target == 1 && Extra->Reward == 137 && Monster->Health == 80 && Monster->Power == 5 &&
            Monster->RespawnMs == 8000);
        TestTrue(TEXT("野外调参只更新绑定的同类定义"), Apply(P::WildHealth, 135) && Apply(P::WildPower, 22) &&
            Apply(P::WildDown, 7000) && Monsters.CaptureValues(World) && !Catalog.CaptureValues(World) &&
            Monsters.Find(6101)->Health == 135 && Monsters.Find(6101)->Power == 22 &&
            Monsters.Find(6101)->RespawnMs == 7000 && Monsters.Find(6102)->Health == 120 &&
            Monsters.Find(6102)->Power == 16 && Monsters.Find(6102)->RespawnMs == 18000 &&
            Monsters.Find(DefaultMonster)->Health == 140);
        const int32 OfferVersion = Catalog.Version;
        const int32 MonsterVersion = Monsters.Version;
        // 从世界目录取得一份真实的接单报价，再经过调参通知与服务端选单的版本检查。
        const auto Action = EGHAction::Accept;
        const auto Offered = GH::Journey::SelectDefinition(*Game, Action, DefaultQuest);
        if (!TestTrue(TEXT("调参通知已更新委托与怪物"), Offered.Result == EGHResult::Success &&
            Offered.Quest && Offered.Quest->Target == 2 && Offered.Quest->Reward == 125 &&
            Live->Monsters().Find(6101) && Live->Monsters().Find(6101)->Health == 135)) return false;
        TestTrue(TEXT("交单必须指定快照编号，召唤可指定委托，二者均不接受目录报价"),
            GH::Journey::SelectDefinition(*Game, EGHAction::TurnIn, 0).Result == EGHResult::Invalid &&
            GH::Journey::SelectDefinition(*Game, EGHAction::TurnIn, DefaultQuest, 0).Result == EGHResult::Success &&
            GH::Journey::SelectDefinition(*Game, EGHAction::TurnIn, DefaultQuest, Offered.Version).Result == EGHResult::Invalid &&
            GH::Journey::SelectDefinition(*Game, EGHAction::Hunt, DefaultQuest, 0).Result == EGHResult::Success &&
            GH::Journey::SelectDefinition(*Game, EGHAction::Hunt, DefaultQuest, Offered.Version).Result == EGHResult::Invalid);
        const auto Quote = GH::Offers::QuoteVersion(Action, World, Offered.Version);
        const int32 LiveMonsterVersion = Live->Monsters().Version;
        const int32 LiveLootVersion = Live->Loot().Version;
        TestTrue(TEXT("改掉落只更新相关表，不使在途接单或怪物版本失效"), Apply(P::LootTwo, 0) && Loot.CaptureValues(World) &&
            !Catalog.CaptureValues(World) && !Monsters.CaptureValues(World) && Catalog.Version == OfferVersion &&
            Monsters.Version == MonsterVersion && Live->Monsters().Version == LiveMonsterVersion &&
            Live->Loot().Version != LiveLootVersion && Live->Loot().Find(7001) && Live->Loot().Find(7001)->TotalWeight() == 7 &&
            Loot.Version != LootVersion && Loot.Find(7001)->Version != TableVersion &&
            Loot.Find(7001)->TotalWeight() == 7 && Loot.Find(7001)->Draw(6) &&
            Loot.Find(7001)->Draw(6)->Amount == 3 && Fixed->Version == FixedVersion);
        const auto Selected = GH::Journey::SelectDefinition(*Game, Action, DefaultQuest, Offered.Version);
        FGHQuestLog Accepted;
        TestTrue(TEXT("调权前报价仍可接单，真正修改委托后旧版失效且旧单不变"),
            Selected.Result == EGHResult::Success && GH::Offers::QuoteVersion(Action, World, Selected.Version) == Quote &&
            GH::Quests::AcceptQuest(Accepted, Selected.Quest) == EGHResult::Success && Apply(P::QuestReward, 126) &&
            GH::Journey::SelectDefinition(*Game, Action, DefaultQuest, Offered.Version).Result == EGHResult::Stale &&
            Accepted.Get(DefaultQuest).Reward == 125 && Accepted.Get(DefaultQuest).Target == 2);
        TestFalse(TEXT("有效值未变不重发"), Loot.CaptureValues(World));
        TArray<double> Values;
        for (const auto& Param : GH::Debug::Definitions()) Values.Add(Store->Get(Param.Id));
        TestTrue(TEXT("当前权重有效"), Loot.AllowsWeights(Values));
        Values[uint16(P::LootOne)] = 0;
        TestFalse(TEXT("某张表权重归零时拒绝整批"), Loot.AllowsWeights(Values));
        TestTrue(TEXT("恢复默认值后版本复原"), Catalog.CaptureValues(nullptr) && Catalog.Version == Version &&
            Monsters.CaptureValues(nullptr) && Monsters.Version == SpeciesVersion &&
            Loot.CaptureValues(nullptr) && Loot.Version == LootVersion);
    }
    return true;
}
#endif
