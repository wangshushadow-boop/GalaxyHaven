#include "Action/GHActions.h"
#include "Debug/GHDebug.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHDebugCombatTest, "GalaxyHaven.Debug.CombatRules",
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHDebugCombatTest::RunTest(const FString&)
{
    using P = EGHParam;
    auto* World = UWorld::CreateWorld(EWorldType::Game,false);
    auto* Store = World->GetSubsystem<UGHDebugTuning>();
    if (TestNotNull(TEXT("本局调参"), Store))
    {
        FGHDebugBatch Batch;
        const auto Apply = [&](TArray<FGHDebugChange> Changes)
        {
            Batch.Base = Store->Revision(Changes[0].Id());
            Batch.Changes = MoveTemp(Changes);
            return Store->Apply(Batch,false);
        };
        const int32 Before = Store->Revision(P::FullMs);
        TestFalse(TEXT("分档不能重合"),Apply({{P::LightMs,600},{P::FullMs,1600}}).Ok());
        TestFalse(TEXT("连段须在收招前开放"),Apply({{P::ComboOpenMs,450}}).Ok());
        TestEqual(TEXT("拒绝不改时长"),Store->Get(P::FullMs),1200.);
        TestEqual(TEXT("拒绝不升版"),Store->Revision(P::FullMs),Before);
        TestTrue(TEXT("成组调整时间"),Apply({{P::LightMs,250},{P::HeavyMs,700},{P::FullMs,1500}}).Ok());
        FGHChargeTiming Timing;
        Timing.LightMs = int32(Store->Get(P::LightMs));
        Timing.HeavyMs = int32(Store->Get(P::HeavyMs));
        Timing.FullMs = int32(Store->Get(P::FullMs));
        using GH::Melee::EStage;
        TestTrue(TEXT("按调整后的边界分档"),Timing.Stage(249) == EStage::Tap &&
            Timing.Stage(250) == EStage::Light && Timing.Stage(699) == EStage::Light &&
            Timing.Stage(700) == EStage::Heavy && Timing.Stage(1499) == EStage::Heavy &&
            Timing.Stage(1500) == EStage::Full && Timing.Stage(3500) == EStage::Expired);
        TestFalse(TEXT("窗口交叠拒绝"),Apply({{P::Power,25},{P::FirstEndMs,241}}).Ok());
        TestFalse(TEXT("招架超出举盾时长"),Apply({{P::ParryMs,601}}).Ok());
        const FGHTrainingSnapshot Swing(World);
        TestTrue(TEXT("下一招生效"),Apply({{P::Power,25}}).Ok());
        TestEqual(TEXT("当前攻击仍按旧快照"),Swing.MultiHit.Power,20);
        if (GH::Debug::Enabled())
            TestEqual(TEXT("新动作读取本局覆盖"),FGHTrainingSnapshot(World).MultiHit.Power,25);
        TestEqual(TEXT("类默认值不变"),GetDefault<UGHTrainingRules>()->MultiHit.Power,20);
        TestTrue(TEXT("恢复配置"),Apply({{P::Power,0,true}}).Ok());
        TestEqual(TEXT("恢复本局配置"),FGHTrainingSnapshot(World).MultiHit.Power,20);
    }
    World->DestroyWorld(false);
    return true;
}
#endif
