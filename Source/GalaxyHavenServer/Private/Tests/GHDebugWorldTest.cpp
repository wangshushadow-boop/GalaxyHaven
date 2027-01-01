#include "Planet/GHWildlife.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Components/BoxComponent.h"
#include "Debug/GHDebug.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Tests/GHPlanetTestStage.h"
#include "Planet/GHHomeScene.h"
#include "Planet/GHPlanetCharacter.h"
#include "Planet/GHWildBeast.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHDebugWorldTest, "GalaxyHaven.Debug.World",
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHDebugWorldTest::RunTest(const FString&)
{
    using P = EGHParam;
    using namespace GH::Planet;
    UWorld* World = nullptr;
    for (const auto& Context : GEngine->GetWorldContexts())
        if (Context.World() && Context.World()->GetNetMode() == NM_DedicatedServer) World = Context.World();
    if (!TestNotNull(TEXT("专用服"), World)) return false;
    auto* AI = World->GetSubsystem<UGHWildlife>();
    auto* Store = World->GetSubsystem<UGHDebugTuning>();
    if (!TestTrue(TEXT("调参和野兽服务"), Store && AI)) return false;

    const auto Apply = [Store](TArray<FGHDebugChange> Changes)
    {
        FGHDebugBatch Batch;
        Batch.Base = Store->Revision(Changes[0].Id());
        Batch.Changes = MoveTemp(Changes);
        return Store->Apply(Batch, false);
    };
    const auto Previous = Store->Revision(P::WildDetection);
    TestFalse(TEXT("发现距离超过丢失距离"), Apply({{P::WildDetection,1300},{P::WildLose,1200}}).Ok());
    TestFalse(TEXT("种群下限大于上限"), Apply({{P::WildMin,21},{P::WildMax,10}}).Ok());
    TestEqual(TEXT("拒绝不升版"), Store->Revision(P::WildDetection), Previous);

    const auto CheckBrush = [&](ETool Tool, P Radius)
    {
        FTerrainBrush Brush(Tool);
        TestEqual(TEXT("无世界的默认档取自参数声明"), Brush.RadiusCm(), GH::Debug::Read(nullptr, Radius));
        Brush.Tune(World);
        TestEqual(GH::Debug::Def(Radius).Key, Brush.RadiusCm(), Store->Get(Radius));
        TestTrue(TEXT("地形快照读取同一世界的规则"), Brush.RangeCm == Store->Get(P::TerrainReach) &&
            Brush.StepCm == Store->Get(P::TerrainStep) && Brush.LengthM == Store->Get(P::TerrainDepth) &&
            Brush.StrengthPa == Store->Get(P::TerrainStrength) * 1.e6 && Brush.Harvest == Store->Get(P::TerrainYield));
    };
    CheckBrush(ETool::Dig, P::TerrainDig);
    CheckBrush(ETool::Fill, P::TerrainFill);
    CheckBrush(ETool::Tunnel, P::TerrainTunnel);
    if (!GH::Debug::Enabled())
    {
        AddInfo(TEXT("未启用 -GHDebugTools，未运行实际模拟和施工热调"));
        return true;
    }
    if (!TestTrue(TEXT("使用全新空服"), !World->GetNumPlayerControllers() && !Previous &&
        !Store->Revision(P::TerrainReach))) return false;

    return GH::PlanetTests::OnStage(*this, *World, [this, World, AI, Store, Apply](AGHHomeScene*, FVector Origin)
    {
        auto* Controller = World->SpawnActor<APlayerController>();
        auto* Player = World->SpawnActor<AGHExplorerCharacter>(Origin, FRotator::ZeroRotator);
        auto* Floor = World->SpawnActor<AActor>();
        auto* Beast = World->SpawnActor<AGHWildBeast>(Origin + FVector(1100,0,-5), FRotator(0,180,0));
        const auto ResetTerrain = [&]()
        {
            return Apply({{P::TerrainStep,0,true},{P::TerrainDig,0,true},{P::TerrainFill,0,true},
                {P::TerrainDepth,0,true},{P::TerrainTunnel,0,true},{P::TerrainYield,0,true}});
        };
        ON_SCOPE_EXIT
        {
            for (AActor* Actor : TArray<AActor*>{Player, Controller, Beast, Floor})
                if (IsValid(Actor)) Actor->Destroy();
            Apply({{P::WildDetection,0,true}});
            Apply({{P::WildWindup,0,true},{P::WildPower,0,true}});
            ResetTerrain();
        };
        if (!TestTrue(TEXT("临时平地和目标"), Player && Controller && Floor && Beast)) return false;
        Controller->Possess(Player);
        TestEqual(TEXT("角色出生生命取自世界"), Player->Health(), int32(Store->Get(P::HealthLimit)));
        TestEqual(TEXT("角色出生体力取自世界"), Player->Stamina(), int32(Store->Get(P::StaminaLimit)));
        auto* Ground = NewObject<UBoxComponent>(Floor);
        Ground->InitBoxExtent(FVector(3000,3000,10));
        Ground->SetWorldLocation(Origin - FVector(0,0,100));
        Ground->SetCollisionObjectType(ECC_WorldStatic);
        Ground->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
        Ground->SetCollisionResponseToAllChannels(ECR_Block);
        Ground->ComponentTags.Add(TEXT("HomeSurface"));
        Ground->RegisterComponent();
        UGHWildlife::FWalker Walker;
        Walker.Beast = Beast;
        Walker.Home = Beast->GetActorLocation();
        Walker.Steps = 100;
        TArray<AGHPlanetCharacter*> Players{Player};
        AI->Simulate(Walker, Players);
        TestTrue(TEXT("原距离看不见十一米目标"), Beast->Phase() == EGHWildPhase::Roam);
        TestTrue(TEXT("扩大到十二米"), Apply({{P::WildDetection,1200}}).Ok());
        TestTrue(TEXT("调值不直接触发追击"), Beast->Phase() == EGHWildPhase::Roam);
        AI->Simulate(Walker, Players);
        TestTrue(TEXT("下一次感知锁定目标"), Beast->Phase() == EGHWildPhase::Chase && Beast->Target() == Player);
        for (int32 I = 0; I < 40 && Beast->Phase() == EGHWildPhase::Chase; ++I) AI->Simulate(Walker, Players);
        TestTrue(TEXT("进入预警"), Beast->Phase() == EGHWildPhase::Windup);
        TestTrue(TEXT("更改下轮伤害"), Apply({{P::WildPower,21},{P::WildWindup,300}}).Ok());
        TestEqual(TEXT("已预警的伤害保持"), Beast->CounterInput().Power, 12);

        const auto Description = DescribePlanet(TEXT("H1"), 200, 2026, 0, TEXT("Home"));
        if (!Description) return false;
        const auto Initial = FHomeTerrain::Create(*Description);
        if (!Initial) return false;
        const auto& Terrain = *Initial;
        FTerrainBrush Brush(ETool::Tunnel);
        Brush.Tune(World);
        const FVector Start(0,0,40);
        const auto Before = Terrain.PlanBrush(Brush, Start, -FVector::UpVector, 0);
        TestTrue(TEXT("只调整滚轮步长"), Apply({{P::TerrainStep,60}}).Ok());
        Brush.Tune(World);
        TestEqual(TEXT("步长不改变隧道默认档"), Brush.RadiusCm(), Store->Baseline(P::TerrainTunnel));
        const auto PreviousRevision = Brush.Revision;
        TestTrue(TEXT("调整隧道和产出"), Apply({{P::TerrainDepth,8},{P::TerrainTunnel,250},{P::TerrainYield,2}}).Ok());
        TestEqual(TEXT("旧预览半径不受影响"), Brush.RadiusCm(), Store->Baseline(P::TerrainTunnel));
        Brush.Tune(World);
        const auto After = Terrain.PlanBrush(Brush, Start, -FVector::UpVector, 0);
        int32 Sum = 0;
        for (const auto Amount : After.Amounts) Sum += Amount;
        TestTrue(TEXT("新半径、深度和版本"), Brush.Revision == PreviousRevision + 1 && Brush.LengthM == 8. && Brush.RadiusCm() == 250.);
        TestTrue(TEXT("开凿范围增大且按实体采样计价"), After.Cut.Num() > Before.Cut.Num() && Sum == 2 * After.Cut.Num());
        TestTrue(TEXT("试算未改地形"), Terrain.GetChanges().IsEmpty() && Terrain.Rocks().IsEmpty());
        ++Brush.HalfMeters;
        TestEqual(TEXT("覆盖基准半径后仍可扩大一档"), Brush.RadiusCm(), 310.);
        TestTrue(TEXT("分别调整挖掘和填充基准"), Apply({{P::TerrainDig,20},{P::TerrainFill,590}}).Ok());
        FTerrainBrush Dig(ETool::Dig), Fill(ETool::Fill);
        Dig.Tune(World);
        Fill.Tune(World);
        TestTrue(TEXT("三种工具独立"), Dig.RadiusCm() == 20. && Fill.RadiusCm() == 590. && Brush.RadiusCm() == 310.);
        --Dig.HalfMeters;
        ++Fill.HalfMeters;
        TestTrue(TEXT("合法档位限制到半径边界"), Dig.IsValid() && Fill.IsValid() &&
            Dig.RadiusCm() == GH::Debug::Def(P::TerrainDig).Min && Fill.RadiusCm() == GH::Debug::Def(P::TerrainFill).Max);
        --Dig.HalfMeters;
        TestFalse(TEXT("半径限制不放行非法档位"), Dig.IsValid());
        TestTrue(TEXT("重置地形参数"), ResetTerrain().Ok());
        --Brush.HalfMeters;
        Brush.Tune(World);
        TestTrue(TEXT("重置回世界基准"), Brush.RadiusCm() == Store->Baseline(P::TerrainTunnel) &&
            Brush.StepCm == Store->Baseline(P::TerrainStep) && Brush.LengthM == Store->Baseline(P::TerrainDepth) &&
            Brush.Harvest == Store->Baseline(P::TerrainYield));
        return true;
    });
}
#endif
