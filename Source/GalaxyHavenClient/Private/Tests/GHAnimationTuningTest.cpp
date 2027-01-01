#include "UI/Debug/GHDebugRelated.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include <limits>

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHAnimationTuningTest,"GalaxyHaven.Animation.Tuning",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FGHAnimationTuningTest::RunTest(const FString&)
{
    using namespace GH::Debug;
    auto* World=UWorld::CreateWorld(EWorldType::Game,false);
    auto* Store=World->GetSubsystem<UGHDebugTuning>();
    if (TestNotNull(TEXT("独立调参世界"),Store))
    {
        FGHDebugBatch Batch;
        const auto Id=P::AnimLegFadeStart;
        const double Original=Store->Get(Id);
        Batch.Base=Store->Revision(Id);
        Batch.Changes={{Id,100},{P::AnimLegFadeEnd,80},{P::AnimPickupMs,720}};
        TestFalse(TEXT("预览拒绝反向区间"),Store->Apply(Batch,true,true).Ok());
        TestFalse(TEXT("执行拒绝反向区间"),Store->Apply(Batch,true).Ok());
        TestEqual(TEXT("拒绝后同组时长未变"),Store->Get(P::AnimPickupMs),Store->Baseline(P::AnimPickupMs));
        Batch.Changes={{Id,100},{P::AnimLegFadeEnd,101}};
        TestFalse(TEXT("本机调参不接受共享写入"),Store->Apply(Batch,false).Ok());
        TestTrue(TEXT("两端点同时上调允许预览"),Store->Apply(Batch,true,true).Ok());
        TestEqual(TEXT("预览不改值"),Store->Get(Id),Original);
        TestEqual(TEXT("预览不升版"),Store->Revision(Id),Batch.Base);
        TestTrue(TEXT("提交有效区间"),Store->Apply(Batch,true).Ok());
        TestEqual(TEXT("同领域更新版本"),Store->Revision(P::AnimStrikePeak),Batch.Base+1);
        TestEqual(TEXT("拒绝旧版本"),Store->Apply(Batch,true).Status,FString(TEXT("Stale")));
        Batch.Base=Store->Revision(Id);
        Batch.Changes={{Id,90},{Id,91}};
        TestFalse(TEXT("拒绝重复项"),Store->Apply(Batch,true).Ok());
        Batch.Changes={{Id,std::numeric_limits<double>::quiet_NaN()}};
        TestFalse(TEXT("拒绝非有限值"),Store->Apply(Batch,true).Ok());
        TestEqual(TEXT("失败不影响前次提交"),Store->Get(Id),100.);
        const auto Group=Related(TEXT("Presentation"),[Store](P Key){return Store->Get(Key);});
        const auto Snapshot=Store->Snapshot(1);
        for (const auto Key : Group.Keys)
        {
            TestTrue(TEXT("所有动作控件可在本机调整"),Def(Key).Local());
            TestFalse(TEXT("共享快照不携带动画参数"),Snapshot.Values.ContainsByPredicate(
                [Key](const FGHDebugChange& Change){return Change.Id()==Key;}));
        }
        Batch.Changes={{Id,0,true},{P::AnimLegFadeEnd,0,true}};
        TestTrue(TEXT("恢复联动参数"),Store->Apply(Batch,true).Ok());
        TestEqual(TEXT("恢复本局基线"),Store->Get(Id),Original);
    }
    World->DestroyWorld(false);
    return true;
}
#endif
