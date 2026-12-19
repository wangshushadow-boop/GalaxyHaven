#include "Journey/GHJourneyRules.h"
#include "Debug/GHDebug.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHDebugJourneyTest, "GalaxyHaven.Debug.JourneyRules",
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHDebugJourneyTest::RunTest(const FString&)
{
    using namespace GH::Journey;
    using namespace GH::Inventory;
    using P = EGHParam;
    using A = EGHAction;
    auto* World = UWorld::CreateWorld(EWorldType::Game,false);
    auto* Store = World->GetSubsystem<UGHDebugTuning>();
    if (TestNotNull(TEXT("本局调参"), Store))
    {
        const auto Apply = [&](TArray<FGHDebugChange> Changes)
        {
            FGHDebugBatch Batch;
            Batch.Base = Store->Revision(Changes[0].Id());
            Batch.Changes = MoveTemp(Changes);
            return Store->Apply(Batch,false).Ok();
        };
        const auto Quote = QuoteVersion(A::BuyMetal,World);
        const auto Release = QuoteVersion(A::ReleaseCharge,World);
        TestTrue(TEXT("调整买价"),Apply({{P::BuyMetalPrice,18}}));
        TestFalse(TEXT("掉落不能全为零"),Apply({{P::LootOne,0},{P::LootTwo,0},{P::LootThree,0}}));
        TestEqual(TEXT("拒绝不升版"),Store->Revision(P::LootOne),0);
        TestTrue(TEXT("指定第三档掉落"),Apply({{P::LootOne,0},{P::LootTwo,0}}));
        TestTrue(TEXT("按单锁定奖励"),Apply({{P::QuestTarget,2},{P::QuestReward,125}}));
        TestEqual(TEXT("调价不影响松键"),QuoteVersion(A::ReleaseCharge,World),Release);
        const bool bLive = GH::Debug::Enabled();
        TestTrue(TEXT("旧报价随生效版本失效"),(Quote != QuoteVersion(A::BuyMetal,World)) == bLive);
        TestEqual(TEXT("下次掉落"),Drop(0,World), bLive ? 3 : 1);
        FGHInventorySnapshot Bag;
        Bag.Bag.Init(0,ResourceCount);
        Bag.Chest.Init(0,ResourceCount);
        Bag.Layout.Initialize(Bag.Bag);
        Bag.Revision = 1;
        FGHJourneyCatalog Catalog;
        TestTrue(TEXT("加载测试世界目录"), BuildCatalog(GetDefault<UGHJourneySettings>()->Entries, Catalog).IsEmpty());
        int64 Balance = 100;
        TestTrue(TEXT("只扣当前报价"),Exchange(ResolveDefinition(A::BuyMetal, 0, Catalog), Bag, Balance, World) == EGHResult::Success &&
            Balance == (bLive ? 82 : 85) && Bag.Quantity(Metal) == 1);
        FGHJournal State;
        TestTrue(TEXT("接单"),Advance(A::Accept,State,World) == EGHResult::Success);
        TestTrue(TEXT("修改下一单"),Apply({{P::QuestReward,1},{P::QuestTarget,3}}));
        TestTrue(TEXT("第一场"),Advance(A::Attack,State,World) == EGHResult::Success);
        if (bLive)
            TestTrue(TEXT("目标沿用接单时的两场"),State.Quest == EGHQuest::Active &&
                Advance(A::Attack,State,World) == EGHResult::Success);
        TestTrue(TEXT("交单只发原奖励"),Advance(A::TurnIn,State,World) == EGHResult::Success &&
            State.Balance == (bLive ? 125 : 100));
    }
    World->DestroyWorld(false);
    return true;
}
#endif
