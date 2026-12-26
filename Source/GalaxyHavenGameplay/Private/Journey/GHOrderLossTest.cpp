#include "Journey/GHJourney.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Journey/GHJourneyPlans.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHOrderLossTest, "GalaxyHaven.Server.OrderLoss",
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHOrderLossTest::RunTest(const FString&)
{
    using namespace GH::Inventory;
    UWorld* World = nullptr;
    for (const auto& Context : GEngine->GetWorldContexts())
        if (Context.World() && Context.World()->GetNetMode() == NM_DedicatedServer)
        {
            World = Context.World();
            break;
        }
    if (!TestNotNull(TEXT("需要专用服世界"), World)) return false;
    auto* Owner = World->SpawnActor<AActor>();
    auto* Mill = World->SpawnActor<AGHFieldStation>();
    ON_SCOPE_EXIT
    {
        if (IsValid(Mill)) Mill->Destroy();
        if (IsValid(Owner)) Owner->Destroy();
    };
    if (!TestTrue(TEXT("创建工单与设施"), Owner && Mill)) return false;
    auto* Job = NewObject<UGHJourney>(Owner);
    Job->RegisterComponent();
    auto& J = Job->Journal;
    Mill->SetMillFloor(MAX_int32,8091,{MAX_int32});
    Mill->Operator = Job;
    J.OrderId = 7;
    J.Mill = Mill;
    J.Order = EGHOrder::Running;
    Job->bAtMill = true;
    J.OrderDefinitionId = 2097;
    J.OrderFacilityId = Mill->FacilityId;
    J.OrderInputs.Init(0, ResourceCount);
    J.OrderOutputs.Init(0, ResourceCount);
    J.OrderInputs[Wood] = 1;
    J.OrderInputs[Metal] = 1;
    J.OrderOutputs[Brick] = 2;
    // 安装平台已不存在，设施轮询前到达完工时间。旧计时器重入也只能退料一次。
    Job->FinishOrder();
    Job->FinishOrder();
    TestTrue(TEXT("加工中失去平台仅退原料"), J.Order == EGHOrder::Refund &&
        !J.Mill && !Job->bAtMill && J.OrderId == 7 && J.Revision == 2 &&
        J.OrderFacilityId == 8091 && J.Consumed(Wood) == 1 && J.Consumed(Metal) == 1);
    FGHInventorySnapshot Bag;
    Bag.Bag.Init(0, ResourceCount);
    Bag.Chest.Init(0, ResourceCount);
    Bag.MaterialLimit = 2;
    Bag.Bag[Metal] = 2;
    Bag.Layout.Initialize(Bag.Bag);
    Bag.Revision = 1;
    const auto Before = Bag;
    TestTrue(TEXT("金属装不下时不提前退木材，工单可重领"),
        GH::Journey::CollectOrder(J, Bag) == EGHResult::NoRoom && Bag.Bag == Before.Bag &&
        Bag.Revision == Before.Revision && Bag.Layout.Version == Before.Layout.Version && J.Order == EGHOrder::Refund);
    Bag.MaterialLimit = 3;
    TestTrue(TEXT("腾出空间后一次退齐原料，不发成品"),
        GH::Journey::CollectOrder(J, Bag) == EGHResult::Success && Bag.Revision == 2 &&
        Bag.Quantity(Wood) == 1 && Bag.Quantity(Metal) == 3 && Bag.Quantity(Brick) == 0);
    J.OrderId = 8;
    J.Mill = Mill;
    Job->bAtMill = true;
    J.Order = EGHOrder::Ready;
    // 已完工时由设施真实轮询发现支撑丢失。随后到达的旧完成回调不能覆盖工单。
    Mill->Tick(.1f);
    Job->FinishOrder();
    TestTrue(TEXT("完工后保留原工单和成品"), J.Order == EGHOrder::Ready && J.OrderId == 8 &&
        !J.Mill && !Job->bAtMill && !IsValid(Mill) && J.Produced(Brick) == 2 && J.Revision == 3);
    Bag = Before;
    TestTrue(TEXT("完工后失厂只按快照发成品，不退原料"),
        GH::Journey::CollectOrder(J, Bag) == EGHResult::Success && Bag.Revision == 2 &&
        Bag.Quantity(Brick) == 2 && Bag.Quantity(Wood) == 0 && Bag.Quantity(Metal) == 2);
    return true;
}
#endif
