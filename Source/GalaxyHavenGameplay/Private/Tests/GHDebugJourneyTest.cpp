#include "Journey/GHJourneyRules.h"
#include "Journey/GHQuestCatalog.h"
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
        FGHQuestCatalog Offers;
        TestTrue(TEXT("加载调参后的委托和掉落表"), GH::Quests::BuildCatalog(
            GetDefault<UGHQuestSettings>()->Entries, Offers, World).IsEmpty());
        const auto* Table = Offers.FindTable(7001);
        const auto* Item = Table ? Table->Draw(0) : nullptr;
        TestTrue(TEXT("下次掉落"), Item && Item->Material == Metal && Item->Amount == 3);
        FGHInventorySnapshot Bag;
        Bag.Bag.Init(0,ResourceCount);
        Bag.Chest.Init(0,ResourceCount);
        Bag.Layout.Initialize(Bag.Bag);
        Bag.Revision = 1;
        FGHJourneyCatalog Catalog;
        TestTrue(TEXT("加载测试世界目录"), BuildCatalog(GetDefault<UGHJourneySettings>()->Entries, Catalog).IsEmpty());
        Catalog.CaptureValues(World);
        const auto* Mill = Catalog.Find(DefaultId(A::BuildMill));
        const auto OldQuote = QuoteVersion(A::BuildMill, World);
        const int32 Revision = Catalog.RecipeRevision;
        TestTrue(TEXT("设置下一座锯木厂的费用"), Apply({{P::MillWood,3}}));
        Catalog.CaptureValues(World);
        TestTrue(TEXT("建厂费用与开工报价使用同一版本"),
            Mill && Mill->Inputs.Num() == 1 && Mill->Inputs[0].Item == Wood &&
            Mill->Inputs[0].Quantity.Constant == (bLive ? 3 : 4) &&
            Catalog.RecipeRevision == Revision + 1 &&
            QuoteVersion(A::BuildMill, World) == QuoteVersion(A::StartRecipe, World) &&
            (OldQuote != QuoteVersion(A::BuildMill, World)) == bLive);
        int64 Balance = 100;
        TestTrue(TEXT("只扣当前报价"),Exchange(ResolveDefinition(A::BuyMetal, 0, Catalog), Bag, Balance, World) == EGHResult::Success &&
            Balance == (bLive ? 82 : 85) && Bag.Quantity(Metal) == 1);
        FGHJournal State;
        TestTrue(TEXT("接单"), AcceptQuest(State, Offers.Find(5001)) == EGHResult::Success);
        TestTrue(TEXT("修改下一单"), Apply({{P::QuestReward,1},{P::QuestTarget,3}}) && Offers.CaptureValues(World));
        FGHJournal Next;
        TestTrue(TEXT("新接单使用新值"), AcceptQuest(Next, Offers.Find(5001)) == EGHResult::Success &&
            Next.QuestReward == 1 && Next.QuestTarget == 3);
        TestTrue(TEXT("非目标怪物不计进度"), !CreditDefeat(State, 6091) && State.QuestProgress == 0);
        TestTrue(TEXT("第一场"), CreditDefeat(State, 6001) && State.Quest == EGHQuest::Active &&
            TurnIn(State) == EGHResult::NotReady && State.Balance == 0);
        TestTrue(TEXT("旧单沿用原目标"), CreditDefeat(State, 6001) && State.Quest == EGHQuest::Ready &&
            !CreditDefeat(State, 6001) && State.QuestProgress == 2);
        TestTrue(TEXT("交单只发原奖励一次"), TurnIn(State) == EGHResult::Success &&
            TurnIn(State) == EGHResult::Already && State.Balance == 125 &&
            AcceptQuest(State, Offers.Find(5001)) == EGHResult::Already);
    }
    World->DestroyWorld(false);
    return true;
}
#endif
