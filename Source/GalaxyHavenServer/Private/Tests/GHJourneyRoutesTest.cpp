#include "Action/GHPlayerTransactions.h"
#include "Journey/GHJourneyHandlers.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHJourneyRoutesTest, "GalaxyHaven.Server.JourneyRoutes",
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHJourneyRoutesTest::RunTest(const FString&)
{
    using namespace GH::Journey::Server;
    using namespace GH::Players;
    using A = EGHAction;
    using D = ERoute;
    // 每项操作单独给出预期去向。
    const struct { A Action; D Domain; } Cases[] = {
        {A::Open,D::Camp}, {A::Hunt,D::Encounter},
        {A::Charge,D::Melee}, {A::ReleaseCharge,D::Melee}, {A::CancelCharge,D::Melee},
        {A::Guard,D::Training}, {A::MultiHit,D::Training},
        {A::Dash,D::Skill}, {A::Mount,D::Mount}, {A::Dismount,D::Mount},
        {A::Harvest,D::Resource}, {A::Mine,D::Resource},
        {A::StartRecipe,D::Production},
        {A::Collect,D::Production}, {A::BuildMill,D::Production},
        {A::CraftRecipe,D::Craft},
        {A::StockCraft,D::StockCraft},
        {A::Wear,D::Equipment}, {A::Remove,D::Equipment},
        {A::Accept,D::Quest}, {A::TurnIn,D::Quest}, {A::Loot,D::Reward},
        {A::Learn,D::Learning}, {A::Trade,D::Trade}
    };
    TSet<EGHAction> Seen;
    for (const auto& Case : Cases)
    {
        const auto Actual = Route(Case.Action);
        TestTrue(*FString::Printf(TEXT("操作 %d 的唯一处理领域"), int32(Case.Action)),
            !Seen.Contains(Case.Action) && Actual == Case.Domain);
        Seen.Add(Case.Action);
    }
    const UEnum* Actions = StaticEnum<EGHAction>();
    for (int32 Id = 0; Id <= MAX_uint8; ++Id)
    {
        const bool bDefined = Actions->IsValidEnumValue(Id) && Id != Actions->GetMaxEnumValue();
        TestTrue(TEXT("每个已定义操作都必须补充去向"), Seen.Contains(EGHAction(Id)) == bDefined);
        if (!bDefined) TestTrue(TEXT("未分配的操作编号拒绝"), Route(EGHAction(Id)) == D::Invalid);
    }
    FGHJournal Journal;
    Journal.Revision = 7;
    Journal.WalletChanged = 3;
    Journal.QuestChanged = 5;
    Journal.LootChanged = 6;
    Journal.FacilityChanged = 4;
    FTransactionVersions Intent{};
    Intent.Journal = 3;
    Intent.Action = A::Trade;
    TestTrue(TEXT("错过工单完工或击败通知仍能交易"), JournalMatches(Intent, Journal));
    Intent.Journal = 2;
    TestFalse(TEXT("余额已经改变时必须重新确认"), JournalMatches(Intent, Journal));
    Intent.Journal = 4;
    Intent.Action = A::TurnIn;
    TestFalse(TEXT("交单不能忽略委托进度变化"), JournalMatches(Intent, Journal));
    Intent.Action = A::Loot;
    TestFalse(TEXT("旧请求不能领取下一份掉落"), JournalMatches(Intent, Journal));
    Intent.Journal = 8;
    TestFalse(TEXT("不能引用未来版本"), JournalMatches(Intent, Journal));
    for (const auto Action : { A::StartRecipe, A::Collect })
    {
        Intent.Action = Action;
        Intent.Journal = 3;
        TestFalse(TEXT("工单阶段相同也不能悄悄切换工作地点"), JournalMatches(Intent, Journal));
        Intent.Journal = 4;
        TestTrue(TEXT("与制造无关的任务和掉落变化不阻塞生产"), JournalMatches(Intent, Journal));
        Journal.Quest.Entries.AddDefaulted_GetRef().Kind = EGHQuestKind::Craft;
        TestFalse(TEXT("接到制造委托后旧工时或领取请求需要刷新"), JournalMatches(Intent, Journal));
        Intent.Journal = 5;
        TestTrue(TEXT("已同步制造进度可继续生产"), JournalMatches(Intent, Journal));
        Journal.Quest.Entries.Reset();
    }
    return true;
}
#endif
