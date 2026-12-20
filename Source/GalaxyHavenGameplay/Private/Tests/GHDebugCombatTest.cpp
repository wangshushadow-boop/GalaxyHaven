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
        const int32 BowVersion = Store->Revision(P::BowPower);
        TestEqual(TEXT("专服拒绝本机握弓参数"),Apply({{P::BowGripY,3.5}}).Status,FString(TEXT("Denied")));
        TestEqual(TEXT("握弓位置保持默认"),Store->Get(P::BowGripY),Store->Baseline(P::BowGripY));
        TestFalse(TEXT("按下时与实时骑射参数不能混批"),Apply({{P::BowPower,28},{P::BowYaw,60}}).Ok());
        TestFalse(TEXT("非法箭速整批拒绝"),Apply({{P::BowPower,28},{P::BowSpeed,0}}).Ok());
        TestEqual(TEXT("拒绝不改弓箭伤害"),Store->Get(P::BowPower),Store->Baseline(P::BowPower));
        TestEqual(TEXT("拒绝不升弓箭版本"),Store->Revision(P::BowPower),BowVersion);
        TestTrue(TEXT("同步调整骑射半角"),Apply({{P::BowYaw,60},{P::BowPitch,40}}).Ok());
        TestEqual(TEXT("骑射半角立即生效"),Store->Get(P::BowYaw),60.);
        TestTrue(TEXT("恢复骑射半角"),Apply({{P::BowYaw,0,true},{P::BowPitch,0,true}}).Ok());
        TestEqual(TEXT("恢复骑射基线"),Store->Get(P::BowYaw),Store->Baseline(P::BowYaw));

        const int32 Before = Store->Revision(P::FullMs);
        TestFalse(TEXT("只改末尾追加的近战键也校验"),Apply({{P::TapContactEndMs,90}}).Ok());
        TestFalse(TEXT("剑起点必须为正"),Apply({{P::SwordOffsetMs,-80},{P::TapContactBeginMs,80}}).Ok());
        TestFalse(TEXT("普攻接触不能晚于接段"),Apply({{P::ComboOpenMs,169}}).Ok());
        TestFalse(TEXT("缩短蓄力收招不得截掉剑窗"),Apply({{P::HeavyDurationMs,365},{P::SwordOffsetMs,70}}).Ok());
        TestEqual(TEXT("拒绝后保留旧窗口"),Store->Get(P::TapContactEndMs),145.);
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
        TestEqual(TEXT("新动作读取本局覆盖"),FGHTrainingSnapshot(World).MultiHit.Power,25);
        TestEqual(TEXT("类默认值不变"),GetDefault<UGHTrainingRules>()->MultiHit.Power,20);
        TestTrue(TEXT("恢复配置"),Apply({{P::Power,0,true}}).Ok());
        TestEqual(TEXT("恢复本局配置"),FGHTrainingSnapshot(World).MultiHit.Power,20);
        const double Power = GH::Debug::Read(nullptr, P::CounterPower);
        Store->SetBaseline(P::CounterPower, Power + 1.);
        TestEqual(TEXT("训练服不能反写怪物表的反击力"),Store->Baseline(P::CounterPower),Power);
        TestTrue(TEXT("本局覆盖生效"),Apply({{P::CounterPower,Power == 7. ? 8. : 7.}}).Ok());
        TestEqual(TEXT("新预警按世界读取反击力"),FGHTrainingSnapshot(World).CounterPower,Power == 7. ? 8 : 7);
        TestTrue(TEXT("撤下反击力覆盖"),Apply({{P::CounterPower,0,true}}).Ok());
        TestEqual(TEXT("恢复到业务表基线"),FGHTrainingSnapshot(World).CounterPower,int32(Power));
    }
    World->DestroyWorld(false);
    return true;
}
#endif
