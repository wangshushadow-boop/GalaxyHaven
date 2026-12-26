#include "Journey/GHJourneyHandlers.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHJourneyRoutesTest, "GalaxyHaven.Server.JourneyRoutes",
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHJourneyRoutesTest::RunTest(const FString&)
{
    using namespace GH::Journey::Server;
    using A = EGHAction;
    using D = ERoute;
    // 每项操作单独给出预期去向。保留 Attack 供内部击败事件，线上请求不能调用。
    const struct { A Action; D Domain; bool bChanges; } Cases[] = {
        {A::Open,D::Camp,false}, {A::Hunt,D::Camp,false}, {A::Attack,D::Invalid,false},
        {A::Charge,D::Melee,false}, {A::ReleaseCharge,D::Melee,false}, {A::CancelCharge,D::Melee,false},
        {A::Guard,D::Training,false}, {A::MultiHit,D::Training,false},
        {A::Dash,D::Movement,false}, {A::Mount,D::Movement,false}, {A::Dismount,D::Movement,false},
        {A::Harvest,D::Resource,true}, {A::Mine,D::Resource,true},
        {A::Start,D::Production,true}, {A::StartRecipe,D::Production,true},
        {A::Collect,D::Production,true}, {A::BuildMill,D::Production,true},
        {A::Craft,D::Equipment,true}, {A::CraftRecipe,D::Equipment,true},
        {A::StockCraft,D::StockCraft,true},
        {A::Wear,D::Equipment,true}, {A::Remove,D::Equipment,true},
        {A::Accept,D::Progress,true}, {A::TurnIn,D::Progress,true}, {A::Loot,D::Progress,true},
        {A::Learn,D::Learning,true},
        {A::BuyMetal,D::Trade,true}, {A::BuyBrick,D::Trade,true}, {A::SellMetal,D::Trade,true},
        {A::SellWood,D::Trade,true}, {A::Trade,D::Trade,true}
    };
    TSet<EGHAction> Seen;
    for (const auto& Case : Cases)
    {
        const auto Actual = Route(Case.Action);
        TestTrue(*FString::Printf(TEXT("操作 %d 的唯一处理领域与提交类型"), int32(Case.Action)),
            !Seen.Contains(Case.Action) && Actual == Case.Domain && IsTransaction(Actual) == Case.bChanges);
        Seen.Add(Case.Action);
    }
    TestTrue(TEXT("新增操作必须补充去向"), Seen.Num() == StaticEnum<EGHAction>()->GetMaxEnumValue());
    FGHJournal Journal;
    Journal.Revision = 7;
    Journal.WalletChanged = 3;
    Journal.QuestChanged = 5;
    Journal.LootChanged = 6;
    Journal.FacilityChanged = 4;
    FGHJourneyRequest Intent;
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
    for (const auto Action : { A::Start, A::StartRecipe, A::Collect })
    {
        Intent.Action = Action;
        Intent.Journal = 3;
        TestFalse(TEXT("工单阶段相同也不能悄悄切换工作地点"), JournalMatches(Intent, Journal));
        Intent.Journal = 4;
        TestTrue(TEXT("刷新设施后任务和掉落变化不阻塞生产"), JournalMatches(Intent, Journal));
    }
    for (int32 Id = 0; Id <= MAX_uint8; ++Id)
        if (!Seen.Contains(EGHAction(Id))) TestTrue(TEXT("未定义操作拒绝"), Route(EGHAction(Id)) == D::Invalid);
    return true;
}
#endif
