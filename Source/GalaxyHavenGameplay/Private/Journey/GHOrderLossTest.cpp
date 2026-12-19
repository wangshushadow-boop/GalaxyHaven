#include "Journey/GHJourney.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHOrderLossTest, "GalaxyHaven.Server.OrderLoss",
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHOrderLossTest::RunTest(const FString&)
{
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
    Mill->FloorId = MAX_int32;
    Mill->Operator = Job;
    J.OrderId = 7;
    J.Mill = Mill;
    J.Order = EGHOrder::Running;
    Job->bAtMill = true;
    J.OrderPlanks = 1;
    J.OrderWood = 3;
    // 地基已不存在，设施轮询前到达完工时间。旧计时器重入也只能退料一次。
    Job->FinishOrder();
    Job->FinishOrder();
    TestTrue(TEXT("加工中失去地基仅退原料"), J.Order == EGHOrder::Refund &&
        !J.Mill && !Job->bAtMill && J.OrderId == 7 && J.Revision == 2 && J.OrderWood == 3);
    J.OrderId = 8;
    J.Mill = Mill;
    Job->bAtMill = true;
    J.Order = EGHOrder::Ready;
    Job->MillLost();
    TestTrue(TEXT("完工后保留原工单和成品"), J.Order == EGHOrder::Ready && J.OrderId == 8 &&
        !J.Mill && !Job->bAtMill && J.OrderPlanks == 1 && J.Revision == 3);
    return true;
}
#endif
