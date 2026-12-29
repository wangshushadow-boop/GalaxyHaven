#include "Journey/GHJourneyRules.h"
#include "Players/GHProgressPlans.h"
#include "Quest/GHQuestPlans.h"
#include "Economy/GHTradePlans.h"
#include "Inventory/GHInventoryComponent.h"
#include "Quest/GHQuestCatalog.h"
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
    using GH::Players::TurnIn;
    using P = EGHParam;
    using A = EGHAction;
    using Kind = EGHQuestKind;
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
        const auto Quote = QuoteVersion(A::Trade,World);
        const auto Release = QuoteVersion(A::ReleaseCharge,World);
        TestTrue(TEXT("调整买价"),Apply({{P::BuyMetalPrice,18}}));
        TestFalse(TEXT("掉落不能全为零"),Apply({{P::LootOne,0},{P::LootTwo,0},{P::LootThree,0}}));
        TestEqual(TEXT("拒绝不升版"),Store->Revision(P::LootOne),0);
        TestTrue(TEXT("指定第三档掉落"),Apply({{P::LootOne,0},{P::LootTwo,0}}));
        TestTrue(TEXT("按单锁定奖励"),Apply({{P::QuestTarget,2},{P::QuestReward,125}}));
        TestEqual(TEXT("调价不影响松键"),QuoteVersion(A::ReleaseCharge,World),Release);
        const bool bLive = GH::Debug::Enabled();
        TestTrue(TEXT("旧报价随生效版本失效"),(Quote != QuoteVersion(A::Trade,World)) == bLive);
        FGHQuestCatalog Offers;
        TestTrue(TEXT("加载调参后的委托和掉落表"), GH::Quests::LoadCatalog(Offers, World).IsEmpty());
        const auto* Table = Offers.FindTable(7001);
        const auto* Item = Table ? Table->Draw(0) : nullptr;
        TestTrue(TEXT("下次掉落"), Item && Item->Material == Metal && Item->Amount == 3);
        FGHInventorySnapshot Bag;
        Bag.Layout.Initialize({});
        Bag.Chest.Init(0,ResourceCount);
        Bag.Revision = 1;
        FGHJourneyCatalog Catalog;
        TestTrue(TEXT("加载测试世界目录"), GH::Journey::LoadCatalog(Catalog).IsEmpty());
        Catalog.CaptureValues(World);
        const auto* Mill = ResolveDefinition(A::BuildMill, 8001, Catalog);
        const auto OldQuote = QuoteVersion(A::BuildMill, World);
        const int32 Revision = Catalog.RecipeRevision;
        TestTrue(TEXT("设置下一座锯木厂的费用"), Apply({{P::MillWood,3}}));
        TestEqual(TEXT("开工和即时制作使用同一报价版本"), QuoteVersion(A::StartRecipe, World), QuoteVersion(A::CraftRecipe, World));
        Catalog.CaptureValues(World);
        TestTrue(TEXT("建厂费用与开工报价使用同一版本"),
            Mill && Mill->Inputs.Num() == 1 && Mill->Inputs[0].Item == Wood &&
            Mill->Inputs[0].Quantity.Constant == (bLive ? 3 : 4) &&
            Catalog.RecipeRevision == Revision + 1 &&
            QuoteVersion(A::BuildMill, World) == QuoteVersion(A::StartRecipe, World) &&
            (OldQuote != QuoteVersion(A::BuildMill, World)) == bLive);
        int64 Balance = 100;
        TestTrue(TEXT("只扣当前报价"),GH::Economy::Exchange(ResolveDefinition(A::Trade, 1004, Catalog), Bag, Balance, World) == EGHResult::Success &&
            Balance == (bLive ? 82 : 85) && Bag.Quantity(Metal) == 1);
        FGHQuestProgress State;
        FGHWallet Wallet;
        TestTrue(TEXT("接单"), GH::Quests::AcceptQuest(State, Offers.Find(5001)) == EGHResult::Success &&
            State.Kind == Kind::Defeat && State.CanSummon());
        TestTrue(TEXT("修改下一单"), Apply({{P::QuestReward,1},{P::QuestTarget,3}}) && Offers.CaptureValues(World));
        FGHQuestProgress Next;
        TestTrue(TEXT("新接单使用新值"), GH::Quests::AcceptQuest(Next, Offers.Find(5001)) == EGHResult::Success &&
            Next.Reward == 1 && Next.Target == 3);
        TestTrue(TEXT("非目标类型和怪物不计进度"), !GH::Quests::CreditDefeat(State, Kind::FieldHunt, 6001) &&
            !GH::Quests::CreditDefeat(State, Kind::Defeat, 6091) && State.Progress == 0);
        TestTrue(TEXT("第一场"), GH::Quests::CreditDefeat(State, Kind::Defeat, 6001) && State.Stage == EGHQuest::Active &&
            TurnIn(State, Wallet) == EGHResult::NotReady && Wallet.Balance == 0);
        TestTrue(TEXT("旧单沿用原目标"), GH::Quests::CreditDefeat(State, Kind::Defeat, 6001) && State.Stage == EGHQuest::Ready &&
            !GH::Quests::CreditDefeat(State, Kind::Defeat, 6001) && State.Progress == 2);
        TestTrue(TEXT("交单只发原奖励一次"), TurnIn(State, Wallet) == EGHResult::Success &&
            TurnIn(State, Wallet) == EGHResult::Already && Wallet.Balance == 125 &&
            GH::Quests::AcceptQuest(State, Offers.Find(5001)) == EGHResult::Already);

        const int32 Before = Store->Revision(P::OrderWood);
        TestFalse(TEXT("木材超限拒绝整个配方批次"), Apply({{P::OrderWood,1001},{P::OrderPlanks,2}}));
        TestTrue(TEXT("拒绝后单耗、产量和报价版本不变"), Store->Get(P::OrderWood) == 2 &&
            Store->Get(P::OrderPlanks) == 1 && Store->Revision(P::OrderWood) == Before);
        TestTrue(TEXT("容量等于最大单笔原料时允许下调"), Apply({{P::WoodLimit,4},{P::MaterialLimit,4}}));
        TestFalse(TEXT("收购批量不能超过木材上限"), Apply({{P::SellWoodCount,5}}));
        TestFalse(TEXT("设施成本不能超过木材上限"), Apply({{P::MillWood,5}}));
        TestFalse(TEXT("箱子不能超过木材上限"), Apply({{P::ChestCost,5}}));
        TestFalse(TEXT("制箭不能超过木材上限"), Apply({{P::BowWood,5}}));
        TestFalse(TEXT("整批采集不能超过容量"), Apply({{P::MetalYield,5}}));
        TestFalse(TEXT("产量不能超过容量"), Apply({{P::OrderPlanks,5}}));
        TestTrue(TEXT("费率与容量相等允许调参"), Apply({{P::ChestCost,4}}));
        TestFalse(TEXT("反向下调容量也须复核既有费用"), Apply({{P::WoodLimit,3}}));
        TestTrue(TEXT("拒绝后容量和费用不变"), Store->Get(P::WoodLimit) == 4 && Store->Get(P::ChestCost) == 4);
    }
    World->DestroyWorld(false);
    return true;
}
#endif
