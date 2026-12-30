#include "Data/GHOfferCatalog.h"
#include "Players/GHProgressPlans.h"
#include "Quest/GHQuestPlans.h"
#include "Economy/GHTradePlans.h"
#include "Inventory/GHInventoryComponent.h"
#include "Combat/GHMonsterCatalog.h"
#include "Quest/GHQuestCatalog.h"
#include "Rewards/GHLootTable.h"
#include "Debug/GHDebug.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHDebugJourneyTest, "GalaxyHaven.Debug.JourneyRules",
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHDebugJourneyTest::RunTest(const FString&)
{
    using namespace GH::Offers;
    using namespace GH::Inventory;
    using GH::Players::TurnIn;
    using P = EGHParam;
    using A = EGHAction;
    using Kind = EGHQuestKind;
    const auto* BuyMetalPrice = GH::Debug::Find(TEXT("Economy.BuyMetalPrice"));
    const auto* SellWoodCount = GH::Debug::Find(TEXT("Economy.SellWoodCount"));
    const auto* OrderDurationMs = GH::Debug::Find(TEXT("Crafting.OrderDurationMs"));
    const auto* OrderWood = GH::Debug::Find(TEXT("Crafting.OrderWood"));
    const auto* OrderPlanks = GH::Debug::Find(TEXT("Crafting.OrderPlanks"));
    const auto* MillWood = GH::Debug::Find(TEXT("Crafting.MillWood"));
    if (!BuyMetalPrice || !SellWoodCount || !OrderDurationMs || !OrderWood || !OrderPlanks || !MillWood) { AddError(TEXT("未找到测试所需的报价参数")); return false; }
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
        TestFalse(TEXT("不能低价买金属再原样卖出"), Apply({{BuyMetalPrice->Id,9}}));
        TestFalse(TEXT("拒绝两木加工两板再出售的套利调参"), Apply({{OrderPlanks->Id,2}}));
        TestTrue(TEXT("拒绝套利不修改价格、产量或交易版本"), Store->Get(BuyMetalPrice->Id) == 15 &&
            Store->Get(OrderPlanks->Id) == 1 && QuoteVersion(A::Trade,World) == Quote);
        TestTrue(TEXT("调整买价"),Apply({{BuyMetalPrice->Id,18}}));
        TestFalse(TEXT("掉落不能全为零"),Apply({{P::LootOne,0},{P::LootTwo,0},{P::LootThree,0}}));
        TestEqual(TEXT("拒绝不升版"),Store->Revision(P::LootOne),0);
        TestTrue(TEXT("指定第三档掉落"),Apply({{P::LootOne,0},{P::LootTwo,0}}));
        TestTrue(TEXT("按单锁定奖励"),Apply({{P::QuestTarget,2},{P::QuestReward,125}}));
        TestEqual(TEXT("调价不影响松键"),QuoteVersion(A::ReleaseCharge,World),Release);
        TestTrue(TEXT("旧报价随生效版本失效"),QuoteVersion(A::Trade,World) == Quote + 1);
        FGHLootCatalog Loot;
        FGHMonsterCatalog Monsters;
        FGHQuestCatalog Quests;
        TestTrue(TEXT("分别加载调参后的掉落、怪物与委托目录"), GH::Rewards::LoadCatalog(Loot, World).IsEmpty() &&
            GH::Monsters::LoadCatalog(Monsters, Loot, World).IsEmpty() &&
            GH::Quests::LoadCatalog(Quests, Monsters, Loot, World).IsEmpty());
        const auto* Table = Loot.Find(7001);
        const auto* Item = Table ? Table->Draw(0) : nullptr;
        TestTrue(TEXT("下次掉落"), Item && Item->Material == Metal && Item->Amount == 3);
        FGHInventorySnapshot Bag;
        Bag.Layout.Initialize({});
        Bag.Chest.Init(0, GH::Inventory::MaterialCount());
        Bag.Revision = 1;
        FGHOffers Catalog;
        TestTrue(TEXT("加载测试世界目录"), GH::Offers::LoadCatalog(Catalog).IsEmpty());
        Catalog.CaptureValues(World);
        const auto MillQuote = QuoteVersion(A::BuildMill, World);
        const auto RecipeQuote = QuoteVersion(A::StartRecipe, World);
        const auto TradeQuote = QuoteVersion(A::Trade, World);
        const int32 MillRevision = Catalog.Facilities.Revision;
        const int32 RecipeRevision = Catalog.Recipes.Revision;
        const int32 TradeRevision = Catalog.Shops.Revision;
        TestTrue(TEXT("设置下一座锯木厂的费用"), Apply({{MillWood->Id,3}}));
        Catalog.CaptureValues(World);
        const auto* Mill = ResolveDefinition(A::BuildMill, 8001, Catalog);
        const auto NewMillQuote = QuoteVersion(A::BuildMill, World);
        TestTrue(TEXT("建厂费用只更新设施版本，旧工单与商店报价仍然有效"),
            Mill && Mill->Inputs.Num() == 1 && Mill->Inputs[0].Item == Wood &&
            Mill->Inputs[0].Quantity.Constant == 3 &&
            Catalog.Facilities.Revision == MillRevision + 1 && NewMillQuote == MillQuote + 1 &&
            Catalog.Recipes.Revision == RecipeRevision && QuoteVersion(A::StartRecipe, World) == RecipeQuote &&
            Catalog.Shops.Revision == TradeRevision && QuoteVersion(A::Trade, World) == TradeQuote);
        TestTrue(TEXT("调整加工时长"), Apply({{OrderDurationMs->Id,3200}}));
        Catalog.CaptureValues(World);
        const auto* Recipe = ResolveDefinition(A::StartRecipe, 2001, Catalog);
        TestTrue(TEXT("配方调参不影响建厂和交易，开工与即时制作共用新配方报价"),
            Recipe && Recipe->DurationMs.Constant == 3200 &&
            Catalog.Recipes.Revision == RecipeRevision + 1 && QuoteVersion(A::StartRecipe, World) == RecipeQuote + 1 &&
            QuoteVersion(A::StartRecipe, World) == QuoteVersion(A::CraftRecipe, World) &&
            Catalog.Facilities.Revision == MillRevision + 1 && QuoteVersion(A::BuildMill, World) == NewMillQuote &&
            Catalog.Shops.Revision == TradeRevision && QuoteVersion(A::Trade, World) == TradeQuote);
        int64 Balance = 100;
        TestTrue(TEXT("只扣当前报价"),GH::Economy::Exchange(ResolveDefinition(A::Trade, 1004, Catalog), Bag, Balance, World) == EGHResult::Success &&
            Balance == 82 && Bag.Quantity(Metal) == 1);
        FGHQuestLog State;
        FGHWallet Wallet;
        TestTrue(TEXT("接单"), GH::Quests::AcceptQuest(State, Quests.Find(5001)) == EGHResult::Success &&
            State.Get(5001).Kind == Kind::Defeat && State.CanSummon());
        TestTrue(TEXT("修改下一单"), Apply({{P::QuestReward,1},{P::QuestTarget,3}}) && Quests.CaptureValues(World));
        FGHQuestLog Next;
        TestTrue(TEXT("新接单使用新值"), GH::Quests::AcceptQuest(Next, Quests.Find(5001)) == EGHResult::Success &&
            Next.Get(5001).Reward == 1 && Next.Get(5001).Target == 3);
        TestTrue(TEXT("非目标类型和怪物不计进度"), !GH::Quests::CreditDefeat(State, Kind::FieldHunt, 6001) &&
            !GH::Quests::CreditDefeat(State, Kind::Defeat, 6091) && State.Get(5001).Progress == 0);
        TestTrue(TEXT("第一场"), GH::Quests::CreditDefeat(State, Kind::Defeat, 6001) && State.Get(5001).Stage == EGHQuest::Active &&
            TurnIn(State, 5001, Wallet) == EGHResult::NotReady && Wallet.Balance == 0);
        TestTrue(TEXT("旧单沿用原目标"), GH::Quests::CreditDefeat(State, Kind::Defeat, 6001) && State.Get(5001).Stage == EGHQuest::Ready &&
            !GH::Quests::CreditDefeat(State, Kind::Defeat, 6001) && State.Get(5001).Progress == 2);
        TestTrue(TEXT("交单只发原奖励一次"), TurnIn(State, 5001, Wallet) == EGHResult::Success &&
            TurnIn(State, 5001, Wallet) == EGHResult::Already && Wallet.Balance == 125 &&
            GH::Quests::AcceptQuest(State, Quests.Find(5001)) == EGHResult::Already);

        const int32 Before = Store->Revision(OrderWood->Id);
        TestFalse(TEXT("木材超限拒绝整个配方批次"), Apply({{OrderWood->Id,1001},{OrderPlanks->Id,2}}));
        TestTrue(TEXT("拒绝后单耗、产量和报价版本不变"), Store->Get(OrderWood->Id) == 2 &&
            Store->Get(OrderPlanks->Id) == 1 && Store->Revision(OrderWood->Id) == Before);
        TestTrue(TEXT("容量等于最大单笔原料时允许下调"), Apply({{P::WoodLimit,4},{P::MaterialLimit,4}}));
        TestFalse(TEXT("收购批量不能超过木材上限"), Apply({{SellWoodCount->Id,5}}));
        TestFalse(TEXT("设施成本不能超过木材上限"), Apply({{MillWood->Id,5}}));
        TestFalse(TEXT("箱子不能超过木材上限"), Apply({{P::ChestCost,5}}));
        TestFalse(TEXT("制箭不能超过木材上限"), Apply({{P::BowWood,5}}));
        TestFalse(TEXT("整批采集不能超过容量"), Apply({{P::MetalYield,5}}));
        TestFalse(TEXT("产量不能超过容量"), Apply({{OrderPlanks->Id,5}}));
        TestTrue(TEXT("费率与容量相等允许调参"), Apply({{P::ChestCost,4}}));
        TestFalse(TEXT("反向下调容量也须复核既有费用"), Apply({{P::WoodLimit,3}}));
        TestTrue(TEXT("拒绝后容量和费用不变"), Store->Get(P::WoodLimit) == 4 && Store->Get(P::ChestCost) == 4);
    }
    World->DestroyWorld(false);
    return true;
}
#endif
