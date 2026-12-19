#include "Journey/GHJourney.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Planet/GHEquipment.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHProductionPoseTest, "GalaxyHaven.Server.ProductionPose",
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHProductionPoseTest::RunTest(const FString&)
{
    UWorld* World = nullptr;
    for (const auto& Context : GEngine->GetWorldContexts())
        if (Context.World() && Context.World()->GetNetMode() == NM_DedicatedServer)
        {
            World = Context.World();
            break;
        }
    if (!TestNotNull(TEXT("需要专用服世界"), World)) return false;
    auto* Camp = World->SpawnActor<AGHFieldStation>();
    auto* First = World->SpawnActor<AActor>();
    auto* Second = World->SpawnActor<AActor>();
    ON_SCOPE_EXIT
    {
        if (IsValid(First)) First->Destroy();
        if (IsValid(Second)) Second->Destroy();
        if (IsValid(Camp)) Camp->Destroy();
    };
    if (!TestTrue(TEXT("生成双会话与公共设施"), Camp && First && Second)) return false;
    const auto Start = [Camp](AActor* Owner)
    {
        auto* Job = NewObject<UGHJourney>(Owner);
        Job->RegisterComponent();
        Job->Journal.Camp = Camp;
        Job->Journal.Order = EGHOrder::Running;
        Job->Journal.OrderId = 1;
        Job->SetOperating(true);
        return Job;
    };
    const int32 Revision = Camp->Revision;
    auto* A = Start(First);
    const double Started = Camp->OperationStart();
    A->SetOperating(true);
    auto* B = Start(Second);
    TestTrue(TEXT("重入与两人的同号工单都不重启"), Camp->IsOperating() && Camp->OperationStart() == Started);
    A->FinishOrder();
    A->FinishOrder();
    TestTrue(TEXT("一人完工不影响另一人"), Camp->IsOperating() && B->Journal.Order == EGHOrder::Running &&
        A->Journal.Order == EGHOrder::Ready && A->Journal.Revision == 2);
    Second->Destroy();
    TestTrue(TEXT("末名用户离开停机且不改变资源版本"), !Camp->IsOperating() && Camp->Revision == Revision);

    // 地基先消失的工单只退料一次。将该测试设施切换成无支撑锯木厂。
    Camp->FloorId = MAX_int32;
    A->Journal.Mill = Camp;
    A->bAtMill = true;
    A->Journal.Order = EGHOrder::Running;
    ++A->Journal.OrderId;
    A->SetOperating(true);
    A->FinishOrder();
    TestTrue(TEXT("失去地基停机"), !Camp->IsOperating() && A->Journal.Order == EGHOrder::Refund);
    FGHWorkCue Cue;
    Cue.Gesture = EGHWorkGesture::Harvest;
    Cue.Life = 2;
    Cue.Id = 3;
    TestTrue(TEXT("短事件只接受当前代次的新序号"), Cue.IsNew(2,2) && !Cue.IsNew(3,2) &&
        !Cue.IsNew(2,3) && !Cue.IsNew(2,4));
    return true;
}
#endif
