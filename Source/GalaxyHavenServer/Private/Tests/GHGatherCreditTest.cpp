#include "Quest/GHGatherCredit.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Inventory/GHInventoryComponent.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Players/GHPlayerSession.h"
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
    return true;
}
#endif
