#include "Resource/GHHarvest.h"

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
    const int32 Mine = CampSlot(EGHAction::Mine);
    if (!TestTrue(TEXT("采集点位与委托材料一致"), Mine != INDEX_NONE && CampSources[Mine].Item == GH::Inventory::Metal &&
        CanGather(GH::Inventory::Metal) && !CanGather(GH::Inventory::Plank) && CampSlot(EGHAction::Open) == INDEX_NONE)) return false;
    FGHQuestDefinition Offer;
    Offer.Id = 5291;
    Offer.Kind = EGHQuestKind::Gather;
    Offer.Material = GH::Inventory::Metal;
    Offer.Target = 5;
    Offer.Reward = 75;
    FGHSessionSnapshot Saved;
    using GH::Players::PlanAcceptance;
    for (bool bLayout : {false, true})
    {
        auto Limited = Bag;
        auto& Version = bLayout ? Limited.Layout.Version : Limited.Revision;
        FGHQuestLog Candidate;
        for (int32 Left = 0; Left < Offer.Target; ++Left)
        {
            Version = GH::Inventory::LastRegularVersion - Left;
            if (!TestTrue(TEXT("库存或格位写入不足，预览与接单均拒绝且不占用委托"),
                PlanAcceptance(Saved.Journal, &Offer, &Limited) == R::InventoryLimit &&
                PlanAcceptance(Saved.Journal, &Offer, &Limited, &Candidate) == R::InventoryLimit &&
                !Candidate.Get(Offer.Id).Id && !Saved.Journal.Quest.Get(Offer.Id).Id)) return false;
        }
        Version = GH::Inventory::LastRegularVersion - Offer.Target;
        if (!TestTrue(TEXT("刚好够逐份入包时允许接单"),
            PlanAcceptance(Saved.Journal, &Offer, &Limited) == R::Success &&
            PlanAcceptance(Saved.Journal, &Offer, &Limited, &Candidate) == R::Success &&
            Candidate.Get(Offer.Id).RemainingGather() == Offer.Target && Candidate.Get(Offer.Id).LastGatherOperation == Limited.Revision))
            return false;
        FGHJournal Busy;
        Busy.Production.Places[0].Order.Stage = EGHOrder::Running;
        Busy.Production.Places[0].Order.FacilityId = 1;
        auto& Pending = bLayout ? Busy.Production.Places[0].Order.Inputs : Busy.Production.Places[0].Order.Outputs;
        Pending.Init(0, GH::Inventory::MaterialCount());
        Pending[Offer.Material] = Limited.Limit(Offer.Material) - Limited.Quantity(Offer.Material) - Offer.Target + 1;
        if (!TestTrue(TEXT("工单成品或退料也要占用空间，需多留一次清理写入"),
            PlanAcceptance(Busy, &Offer, &Limited) == R::DeliveryBlocked && !Busy.Quest.Get(Offer.Id).Id)) return false;
        --Version;
        TestTrue(TEXT("清理后可同时完成采集和工单"), PlanAcceptance(Busy, &Offer, &Limited) == R::Success);

        Busy.Quest = Candidate;
        Busy.Quest.Entries[0].Progress = Offer.Target - 1;
        Version = GH::Inventory::LastRegularVersion - 1;
        const int32 Space = Limited.Limit(Offer.Material) - Limited.Quantity(Offer.Material);
        Pending[Offer.Material] = Space - 1;
        const auto Reserved = Busy.PendingGrants();
        int32 Remaining = 3;
        auto Trial = Limited;
        TestTrue(TEXT("只剩一份可用容量时，营地只扣一份并保留交付空间"),
            PlanHarvest(CampSources[Mine], Remaining, Trial, World, Reserved) == R::Success &&
            Remaining == 2 && Trial.Quantity(Offer.Material) == Limited.Quantity(Offer.Material) + 1 &&
            Reserved.Check(Trial, &Limited) == GH::Inventory::EChange::Success);
        --Version;
        TestTrue(TEXT("还能清理时按完整批次开采"), Reserved.GatherLimit(Limited, Offer.Material, 3, Space) == 3);
    }
    if (!TestTrue(TEXT("接单时记录库存版本"),
        PlanAcceptance(Saved.Journal, &Offer, &Bag, &Saved.Journal.Quest) == R::Success)) return false;
    Session->RestorePlayer(MoveTemp(Saved));
    const auto& Journal = Session->State();
    const int32 Start = Journal.Revision;
    auto Next = Bag;
    int32 Remaining = 1;
    if (!TestTrue(TEXT("矿点只剩一份，按实得量记账"),
        PlanHarvest(CampSources[Mine], Remaining, Next, World, {}) == R::Success &&
        !Remaining && Next.Quantity(Offer.Material) == Bag.Quantity(Offer.Material) + 1)) return false;
    int32 Supply = 1;
    const auto Take = [&]{ Supply = Remaining; };
    constexpr auto GatherGrant = GH::Inventory::EGrant::Gather;
    TestTrue(TEXT("过期提交不消耗点位或推进任务"), Inventory->CommitSnapshot(MoveTemp(Next), Before,
        Bag.Layout.Version + 1, Take, GatherGrant) == R::Stale && Supply == 1 && Journal.Revision == Start &&
        !Journal.Quest.Get(Offer.Id).Progress);
    bool bObserved = false;
    Inventory->WearChanged.BindLambda([&](uint8, bool)
    {
        bObserved = Bag.Revision == Before + 1 && Journal.Quest.Get(Offer.Id).Progress == 1 && !Supply;
    });
    const auto Result = Inventory->CommitSnapshot(MoveTemp(Next), Before, Bag.Layout.Version, Take, GatherGrant);
    Inventory->WearChanged.Unbind();
    if (!TestTrue(TEXT("库存观察者只看见已提交结果"),
        Result == R::Success && bObserved && Journal.Revision == Start + 1)) return false;
    FText Error;
    GH::Inventory::FAmounts Metal{};
    Metal[Offer.Material] = 1;
    TestTrue(TEXT("旧版本重试不重复推进"), !Inventory->ApplyMaterials(Metal, Before, Error, GatherGrant) &&
        Journal.Quest.Get(Offer.Id).Progress == 1 && Journal.Revision == Start + 1);

    FGHPlayerInventory Stored;
    Session->ReleasePlayer(Saved);
    Inventory->ReleasePlayer(Stored);
    Inventory->RestorePlayer(MoveTemp(Stored));
    Session->RestorePlayer(MoveTemp(Saved));
    TestTrue(TEXT("重连保留去重记录"), !Inventory->ApplyMaterials(Metal, Before, Error, GatherGrant) &&
        Journal.Quest.Get(Offer.Id).Progress == 1 && Journal.Quest.Get(Offer.Id).LastGatherOperation == Before + 1 &&
        Journal.Revision == Start + 1);

    Session->ReleasePlayer(Saved);
    auto& Last = Saved.Journal;
    Last.Quest = {};
    Last.Production.Places[0].Order.Stage = EGHOrder::Running;
    Saved.Production.FindOrAdd(0).Remaining = 60.f;
    FGHQuestLog Mining;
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
    const int32 Edge = Bag.Revision;
    GH::Inventory::FAmounts Mixed{};
    Mixed[GH::Inventory::Soil] = Mixed[GH::Inventory::Stone] = 1;
    TestTrue(TEXT("命中目标的整批采集被拒，库存与进度均不变"),
        !Inventory->ApplyMaterials(Mixed, Edge, Error, GatherGrant) && !Error.IsEmpty() &&
        Bag.Revision == Edge && !Journal.Quest.Get(Offer.Id).Progress && Journal.Revision == MAX_int32 - 2);
    TestTrue(TEXT("无关采集无需占用日志版本"),
        GH::Players::TransactionMatches({EGHAction::Mine, Journal.Revision, Edge, Bag.Layout.Version}, Journal, &Bag) &&
        Inventory->ApplyMaterials(Metal, Edge, Error, GatherGrant));
    TestTrue(TEXT("非目标金属正常入包"), Bag.Revision == Edge + 1 && !Journal.Quest.Get(Offer.Id).Progress);

    Session->ReleasePlayer(Saved);
    Last.Revision = MAX_int32 - 4;
    Last.Quest.Entries[0].Material = GH::Inventory::Wood;
    Session->RestorePlayer(MoveTemp(Saved));
    GH::Inventory::FAmounts Wood{};
    Wood[GH::Inventory::Wood] = 1;
    if (!TestTrue(TEXT("伐木可以使用预留的进度版本"), !Journal.CanAdvance() &&
        Inventory->ApplyMaterials(Wood, Edge + 1, Error, GatherGrant))) return false;
    auto Completed = Journal.Quest;
    auto Wallet = Journal.Wallet;
    if (!TestTrue(TEXT("交单不占用工单保留版本"), Completed.Get(Offer.Id).Stage == EGHQuest::Ready &&
        !Journal.CanAdvance(EGHAction::Trade) && Journal.CanAdvance(EGHAction::TurnIn) &&
        GH::Players::TurnIn(Completed, Offer.Id, Wallet) == R::Success)) return false;
    Session->CommitQuest(MoveTemp(Completed), Wallet);
    TestTrue(TEXT("工单仍可完工与领取"), Journal.Wallet.Balance == 75 &&
        Journal.Revision == MAX_int32 - 2 && !Journal.CanAdvance());

    // 恢复只有五次普通写入的背包，普通入库不能冒用采集额度。
    Session->ReleasePlayer(Saved);
    Inventory->ReleasePlayer(Stored);
    Saved = {};
    Offer.Material = GH::Inventory::Metal;
    Offer.Target = 5;
    Stored.Snapshot.Revision = Stored.Snapshot.Layout.Version = GH::Inventory::LastRegularVersion - Offer.Target;
    Inventory->RestorePlayer(MoveTemp(Stored));
    if (!TestTrue(TEXT("接单并恢复库存预留"),
        PlanAcceptance(Saved.Journal, &Offer, &Bag, &Saved.Journal.Quest) == R::Success)) return false;
    Session->RestorePlayer(MoveTemp(Saved));
    const auto Gather = [&](int32 Count)
    {
        auto Gain = Metal;
        Gain[Offer.Material] = Count;
        return Inventory->ApplyMaterials(Gain, Bag.Revision, Error, GatherGrant);
    };
    const auto Deposit = [&]{ return Inventory->ApplyMaterials(Metal, Bag.Revision, Error); };
    TestTrue(TEXT("普通入库不能占用预留，批量采集释放两次写入，余下两份仍可逐次入包"),
        !Deposit() && Bag.ChangesLeft() == 5 && !Journal.Quest.Get(Offer.Id).Progress &&
        Gather(3) && Journal.Quest.Get(Offer.Id).RemainingGather() == 2 &&
        Deposit() && Deposit() && !Deposit() && Bag.ChangesLeft() == 2 && Journal.Quest.Get(Offer.Id).Progress == 3 &&
        Gather(1) && Gather(1) && !Bag.ChangesLeft() && Journal.Quest.Get(Offer.Id).Stage == EGHQuest::Ready &&
        !Journal.Quest.Get(Offer.Id).RemainingGather() && Journal.Quest.ReservedRevisions() == 1);
    return true;
}
#endif
