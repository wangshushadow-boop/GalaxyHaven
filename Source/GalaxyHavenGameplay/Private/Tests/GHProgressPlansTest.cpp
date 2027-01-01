#include "Players/GHProgressPlans.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Abilities/GHSkillCatalog.h"
#include "Economy/GHTradePlans.h"
#include "Combat/GHMonsterDefinition.h"
#include "Inventory/GHInventoryComponent.h"
#include "Data/GHOfferCatalog.h"
#include "Misc/AutomationTest.h"
#include "Quest/GHQuestPlans.h"
#include "Rewards/GHRewardQueue.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHProgressPlansTest, "GalaxyHaven.Progress.Settlement",
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHProgressPlansTest::RunTest(const FString&)
{
    using R = EGHResult;
    using namespace GH;
    FGHQuestDefinition Offer;
    Offer.Id = 1;
    Offer.Kind = EGHQuestKind::FieldHunt;
    Offer.Target = 1;
    Offer.MonsterId = 2;
    Offer.Reward = 9;
    FGHQuestLog Quest;
    FGHWallet Wallet;
    if (!TestTrue(TEXT("接单时锁定目标与报酬"), Quests::AcceptQuest(Quest, &Offer) == R::Success)) return false;
    Offer.Reward = 15;
    TestTrue(TEXT("同编号的营地击败不计入野外委托"),
        !Quests::CreditDefeat(Quest, EGHQuestKind::Defeat, Offer.MonsterId) &&
        Players::TurnIn(Quest, Offer.Id, Wallet) == R::NotReady && !Wallet.Balance);
    if (!TestTrue(TEXT("按任务目标推进一次"), Quests::CreditDefeat(Quest, Offer.Kind, Offer.MonsterId))) return false;
    Wallet.Balance = MAX_int64 - 8;
    TestTrue(TEXT("无法全额入账时保留交单资格"),
        Players::TurnIn(Quest, Offer.Id, Wallet) == R::WalletLimit && Wallet.Balance == MAX_int64 - 8 &&
        Quest.Get(Offer.Id).Stage == EGHQuest::Ready);
    Wallet.Balance = 0;
    TestTrue(TEXT("重试只按原价交单一次"), Players::TurnIn(Quest, Offer.Id, Wallet) == R::Success &&
        Players::TurnIn(Quest, Offer.Id, Wallet) == R::Already && Wallet.Balance == 9 && Quest.Get(Offer.Id).Stage == EGHQuest::Claimed);

    FGHSkillBook Book;
    FGHSkillDefinition Skill;
    Skill.Id = 3;
    Skill.Behavior = EGHSkillBehavior::Passive;
    Skill.LearnPrice = 10;
    TestTrue(TEXT("学习资格与支付能力分开检查"), Book.CheckLearn(&Skill, Quest) == R::Success &&
        Players::Learn(Book, Wallet, &Skill, Quest) == R::Funds && Wallet.Balance == 9 && Book.Learned.IsEmpty());
    Skill.LearnPrice = 9;
    TestTrue(TEXT("重复学习不再扣款"), Players::Learn(Book, Wallet, &Skill, Quest) == R::Success &&
        Players::Learn(Book, Wallet, &Skill, Quest) == R::Already && !Wallet.Balance && Book.Learned.Num() == 1);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHConcurrentQuestsTest, "GalaxyHaven.Progress.ConcurrentQuests",
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHConcurrentQuestsTest::RunTest(const FString&)
{
    using namespace GH;
    using namespace GH::Quests;
    using R = EGHResult;
    FGHQuestLog Log;
    FGHQuestDefinition Offer;
    Offer.Id = 1;
    Offer.Kind = EGHQuestKind::FieldHunt;
    Offer.MonsterId = 6101;
    Offer.Target = 2;
    Offer.Reward = 10;
    if (!TestTrue(TEXT("接取野外委托"), AcceptQuest(Log, &Offer) == R::Success)) return false;
    const int32 AtHit = Log.Entries.Num();
    Offer.Id = 2;
    TestTrue(TEXT("接单前的命中不会追溯计入新委托"), AcceptQuest(Log, &Offer) == R::Success &&
        CreditDefeat(Log, Offer.Kind, Offer.MonsterId, AtHit) && Log.Get(1).Progress == 1 && !Log.Get(2).Progress);
    TestTrue(TEXT("同目标并行推进，完成后不再累加"), CreditDefeat(Log, Offer.Kind, Offer.MonsterId) &&
        Log.Get(1).Stage == EGHQuest::Ready && Log.Get(2).Progress == 1 &&
        CreditDefeat(Log, Offer.Kind, Offer.MonsterId) && Log.Get(1).Progress == 2 && Log.Get(2).Stage == EGHQuest::Ready);
    FGHWallet Wallet;
    TestTrue(TEXT("可逆序按编号交单且各自只奖励一次"), Players::TurnIn(Log, 2, Wallet) == R::Success &&
        Players::TurnIn(Log, 2, Wallet) == R::Already && Players::TurnIn(Log, 1, Wallet) == R::Success &&
        Wallet.Balance == 20 && !Log.ReservedRevisions());

    Offer.Kind = EGHQuestKind::Gather;
    Offer.MonsterId = 0;
    const auto Gather = [&](int32 Id, uint8 Material, int32 Count)
    {
        Offer.Id = Id;
        Offer.Material = Material;
        Offer.Target = Count;
        return AcceptQuest(Log, &Offer, 10) == R::Success;
    };
    if (!TestTrue(TEXT("同材料共享采集额度，异材料分别预留"), Gather(3, Inventory::Metal, 3) &&
        Gather(4, Inventory::Metal, 5) && Gather(5, Inventory::Wood, 2) &&
        Log.GatherNeeds()[Inventory::Metal] == 5 && Log.GatherNeeds()[Inventory::Wood] == 2 &&
        Log.ReservedRevisions() == 10)) return false;
    Inventory::FAmounts Amounts{};
    Amounts[Inventory::Metal] = 4;
    Amounts[Inventory::Wood] = 1;
    TestTrue(TEXT("同一笔多材料提交对每份委托只结算一次"), CreditGather(Log, Amounts, 11, EGHPlanetRole::Resource) &&
        !CreditGather(Log, Amounts, 11, EGHPlanetRole::Resource) && Log.Get(3).Stage == EGHQuest::Ready &&
        Log.Get(4).Progress == 4 && Log.Get(5).Progress == 1 && Log.ReservedRevisions() == 5);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHRewardDeliveryTest, "GalaxyHaven.Progress.RewardDelivery",
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHRewardDeliveryTest::RunTest(const FString&)
{
    using namespace GH;
    using R = EGHResult;
    using Site = EGHMonsterSite;
    FGHInventorySnapshot Bag;
    Bag.Layout.Initialize({});
    Bag.Revision = 1;
    Bag.WoodLimit = 1;
    FGHRewardQueue Queue;
    FGHLootSummary Summary;
    int32 Taken = 0;
    Queue.AddDrop(FGHRewardDrop{1, 10, 5, Inventory::Wood, 2}, Summary);
    Queue.AddDrop(FGHRewardDrop{2, 11, 6, Inventory::Metal, 1}, Summary);
    const auto Before = Bag.Layout.Version;
    TestTrue(TEXT("两个来源独立去重，拒绝的领取保留队首和背包"),
        Queue.Receipts.Accept(Site::Camp, 1) && Queue.Receipts.Accept(Site::Field, 1) &&
        !Queue.Receipts.Accept(Site::Camp, 1) && !Queue.Receipts.Accept(Site::Field, 1) &&
        Rewards::PlanLoot(Summary, Bag, Taken) == R::NoRoom && !Taken && Bag.Revision == 1 && Bag.Layout.Version == Before &&
        !Bag.Quantity(Inventory::Wood) && Summary.Pending == 2 && Queue.CanCollect(Summary));
    FGHOffer Line;
    Line.Kind = EGHOfferKind::Buy;
    Line.ProductId = int32(Pack::EEntry::Wood);
    Line.Quantity.Constant = 2;
    Line.UnitPrice.Constant = 3;
    int64 Coins = 7;
    TestTrue(TEXT("交易入包被拒绝时不扣钱"), Economy::Exchange(&Line, Bag, Coins, nullptr) == R::NoRoom &&
        Coins == 7 && Bag.Revision == 1 && Bag.Layout.Version == Before);

    Bag.WoodLimit = 2;
    if (!TestTrue(TEXT("库存候选成功，正式提交前队首仍在"), Rewards::PlanLoot(Summary, Bag, Taken) == R::Success &&
        Bag.Quantity(Inventory::Wood) == 2 && Summary.Pending == 2 && Queue.CanCollect(Summary))) return false;
    const auto Old = Summary;
    Queue.Collect(Summary, Taken);
    if (!TestTrue(TEXT("领取后旧摘要失效，第二份掉落保持原表和版本"), !Queue.CanCollect(Old) &&
        Queue.CanCollect(Summary) && Summary.Pending == 1 && Summary.TableId == 11 && Summary.Version == 6 &&
        Rewards::PlanLoot(Summary, Bag, Taken) == R::Success && Bag.Quantity(Inventory::Metal) == 1)) return false;
    Queue.Collect(Summary, Taken);
    TestTrue(TEXT("空队列重试不再发放"), !Queue.CanCollect(Summary) &&
        Rewards::PlanLoot(Summary, Bag, Taken) == R::NotReady && !Taken && Bag.Revision == 3);

    Bag.MaterialLimit = 64;
    FGHRewardDrop Recovery{0, 0, 0, Inventory::Stone, 99};
    TestFalse(TEXT("无来源货物不可随角色保存"), Recovery.ValidSource());
    Recovery.HomeId = TEXT("Home1");
    TestTrue(TEXT("家园回收可随角色保存"), Recovery.ValidSource());
    Queue.AddDrop(Recovery, Summary);
    auto Wrong = Summary;
    Wrong.HomeId = TEXT("Home2");
    if (!TestTrue(TEXT("缩容后按家园分批领取"), !Queue.CanCollect(Wrong) &&
        Rewards::PlanLoot(Summary, Bag, Taken) == R::Success && Taken == 64)) return false;
    Queue.Collect(Summary, Taken);
    Inventory::FAmounts Spent{};
    Spent[Inventory::Stone] = -35;
    if (!TestTrue(TEXT("满包保留同一家园余量"), Summary.HomeId == TEXT("Home1") && Summary.Amount == 35 &&
        Rewards::PlanLoot(Summary, Bag, Taken) == R::NoRoom && !Taken &&
        Bag.PlanMaterials(Spent) == Inventory::EChange::Success &&
        Rewards::PlanLoot(Summary, Bag, Taken) == R::Success && Taken == 35)) return false;
    Queue.Collect(Summary, Taken);
    TestTrue(TEXT("家园物资领完后移除待领记录"), !Summary.Pending && Summary.HomeId.IsEmpty() &&
        Bag.Quantity(Inventory::Stone) == 64 && !Queue.CanCollect(Summary));
    return true;
}
#endif
