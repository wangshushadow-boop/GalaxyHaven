#include "Quest/GHGatherCredit.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Inventory/GHInventoryComponent.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Players/GHPlayerSession.h"
#include "Players/GHPlayerTransactions.h"
#include "Players/GHProgressPlans.h"
#include "Quest/GHQuestPlans.h"
#include "Resource/GHHarvest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHGatherCreditTest, "GalaxyHaven.Server.GatherCredit",
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHGatherCreditTest::RunTest(const FString&)
{
    using namespace GH::Resource;
    using R = EGHResult;
    UWorld* World = nullptr;
    for (const auto& Context : GEngine->GetWorldContexts())
        if (Context.World() && Context.World()->GetNetMode() == NM_DedicatedServer) World = Context.World();
    if (!TestNotNull(TEXT("需要专服"), World)) return false;
    auto* PC = World->SpawnActor<APlayerController>();
    if (!TestNotNull(TEXT("创建玩家"), PC)) return false;
    ON_SCOPE_EXIT { PC->Destroy(); };
    auto* Session = NewObject<UGHPlayerSession>(PC);
    auto* Inventory = NewObject<UGHInventoryComponent>(PC);
    Session->RegisterComponent();
    Inventory->RegisterComponent();
    Inventory->RestorePlayer({});
    const auto& Bag = Inventory->GetSnapshot();
    const int32 Before = Bag.Revision;
    FGHQuestDefinition Offer;
    Offer.Id = 5291;
    Offer.Kind = EGHQuestKind::Gather;
    Offer.Material = GH::Inventory::Metal;
    Offer.Target = 5;
    Offer.Reward = 75;
    FGHSessionSnapshot Saved;
    if (!TestTrue(TEXT("接单时记录库存版本"),
        GH::Quests::AcceptQuest(Saved.Journal.Quest, &Offer, Before) == R::Success)) return false;
    Session->RestorePlayer(MoveTemp(Saved));
    const auto& Journal = Session->State();
    const int32 Start = Journal.Revision;
    auto Next = Bag;
    FHarvestPlan Plan;
    if (!TestTrue(TEXT("矿点只剩一份，按实得量记账"),
        PlanHarvest(false, 1, Next, Plan, World) == R::Success && Plan.Gains[Offer.Material] == 1)) return false;
    const auto Notify = [&]{ FHarvestReceipt::Publish(*PC, Before, Plan.Gains); };
    Notify();
    TestTrue(TEXT("试算和过期提交不通知任务"), Inventory->CommitSnapshot(MoveTemp(Next), Before,
        Bag.Layout.Version + 1, Notify) == R::Stale && Journal.Revision == Start && !Journal.Quest.Progress);
    bool bObserved = false;
    Inventory->WearChanged.BindLambda([&](uint8, bool)
    {
        bObserved = Bag.Revision == Before + 1 && Journal.Quest.Progress == 1;
    });
    const auto Result = Inventory->CommitSnapshot(MoveTemp(Next), Before, Bag.Layout.Version, Notify);
    Inventory->WearChanged.Unbind();
    if (!TestTrue(TEXT("库存观察者只看见已提交结果"),
        Result == R::Success && bObserved && Journal.Revision == Start + 1)) return false;
    Notify();
    TestTrue(TEXT("同一次提交不重复推进"), Journal.Quest.Progress == 1 && Journal.Revision == Start + 1);

    FGHPlayerInventory Stored;
    Session->ReleasePlayer(Saved);
    Inventory->ReleasePlayer(Stored);
    Inventory->RestorePlayer(MoveTemp(Stored));
    Session->RestorePlayer(MoveTemp(Saved));
    Notify();
    TestTrue(TEXT("重连保留去重记录"), Journal.Quest.Progress == 1 &&
        Journal.Quest.LastGatherOperation == Before + 1 && Journal.Revision == Start + 1);

    Session->ReleasePlayer(Saved);
    auto& Last = Saved.Journal;
    Last.Quest = {};
    Last.Order.Stage = EGHOrder::Running;
    Saved.RemainingSeconds = 60.f;
    FGHQuestProgress Mining;
    Offer.Material = GH::Inventory::Stone;
    Offer.Target = 1;
    if (!TestTrue(TEXT("试算采石目标"), GH::Quests::AcceptQuest(Mining, &Offer, Bag.Revision) == R::Success))
        return false;
    Last.Revision = MAX_int32 - 5;
    TestTrue(TEXT("接单预留进度、交单、工单完工和领取"), Last.CanAdvance(EGHAction::Accept, &Mining));
    ++Last.Revision;
    TestFalse(TEXT("少一次写入不能接单"), Last.CanAdvance(EGHAction::Accept, &Mining));

    // 强制恢复一个只够工单结算的临界状态，验证地表最终扣料回调不接受无法记账的收益。
    Last.Quest = MoveTemp(Mining);
    Last.Revision = MAX_int32 - 2;
    Session->RestorePlayer(MoveTemp(Saved));
    FText Error;
    const int32 Edge = Bag.Revision;
    GH::Inventory::FAmounts Mixed{};
    Mixed[GH::Inventory::Soil] = Mixed[GH::Inventory::Stone] = 1;
    TestTrue(TEXT("命中目标的整批采集被拒，库存与进度均不变"),
        !DepositHarvest(*Inventory, Edge, Mixed, Error) && !Error.IsEmpty() &&
        Bag.Revision == Edge && !Journal.Quest.Progress && Journal.Revision == MAX_int32 - 2);
    TestTrue(TEXT("无关采集无需占用日志版本"),
        GH::Players::TransactionMatches({EGHAction::Mine, Journal.Revision, Edge, Bag.Layout.Version}, Journal, &Bag) &&
        DepositHarvest(*Inventory, Edge, Plan.Gains, Error));
    FHarvestReceipt::Publish(*PC, Edge, Plan.Gains);
    TestTrue(TEXT("非目标金属正常入包"), Bag.Revision == Edge + 1 && !Journal.Quest.Progress);

    Session->ReleasePlayer(Saved);
    Last.Revision = MAX_int32 - 4;
    Last.Quest.Material = GH::Inventory::Wood;
    Session->RestorePlayer(MoveTemp(Saved));
    GH::Inventory::FAmounts Wood{};
    Wood[GH::Inventory::Wood] = 1;
    if (!TestTrue(TEXT("伐木可以使用预留的进度版本"), !Journal.CanAdvance() &&
        DepositHarvest(*Inventory, Edge + 1, Wood, Error))) return false;
    FHarvestReceipt::Publish(*PC, Edge + 1, Wood);
    auto Completed = Journal.Quest;
    auto Wallet = Journal.Wallet;
    if (!TestTrue(TEXT("交单不占用工单保留版本"), Completed.Stage == EGHQuest::Ready &&
        !Journal.CanAdvance(EGHAction::Trade) && Journal.CanAdvance(EGHAction::TurnIn) &&
        GH::Players::TurnIn(Completed, Wallet) == R::Success)) return false;
    Session->CommitQuest(MoveTemp(Completed), Wallet);
    TestTrue(TEXT("工单仍可完工与领取"), Journal.Wallet.Balance == 75 &&
        Journal.Revision == MAX_int32 - 2 && !Journal.CanAdvance());
    return true;
}
#endif
