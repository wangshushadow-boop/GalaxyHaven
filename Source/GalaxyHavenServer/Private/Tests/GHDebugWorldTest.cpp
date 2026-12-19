#include "Planet/GHWildlife.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Components/BoxComponent.h"
#include "Debug/GHDebug.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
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

    const auto Apply = [&](TArray<FGHDebugChange> Changes)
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
    if (!GH::Debug::Enabled())
    {
        AddInfo(TEXT("未启用 -GHDebugTools，未运行实际模拟和施工热调"));
        return true;
    }
    if (!TestTrue(TEXT("使用全新空服"), !World->GetNumPlayerControllers() && !Previous &&
        !Store->Revision(P::TerrainReach))) return false;

    const FVector Origin = HomeCenter + FVector(0,0,30000);
    auto* Controller = World->SpawnActor<APlayerController>();
    auto* Player = World->SpawnActor<AGHPlanetCharacter>(Origin, FRotator::ZeroRotator);
    auto* Floor = World->SpawnActor<AActor>();
    auto* Beast = World->SpawnActor<AGHWildBeast>(Origin + FVector(1100,0,-5), FRotator(0,180,0));
    ON_SCOPE_EXIT
    {
        for (AActor* Actor : TArray<AActor*>{Player, Controller, Beast, Floor})
            if (IsValid(Actor)) Actor->Destroy();
        Apply({{P::WildDetection,0,true}});
        Apply({{P::WildWindup,0,true},{P::WildPower,0,true}});
        Apply({{P::TerrainDepth,0,true},{P::TerrainTunnel,0,true},{P::TerrainYield,0,true}});
    };
    if (!TestTrue(TEXT("临时平地和目标"), Player && Controller && Floor && Beast)) return false;
    Controller->Possess(Player);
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
    TestEqual(TEXT("已预警的伤害保持"), Beast->BitePower(), 12);

    FHomeTerrain Terrain(2026, 200);
    FTerrainBrush Brush(ETool::Tunnel);
    Brush.Tune(World);
    const FVector Start(0,0,40);
    const auto Before = Terrain.PlanBrush(Brush, Start, -FVector::UpVector, 0);
    TestTrue(TEXT("调整隧道和产出"), Apply({{P::TerrainDepth,8},{P::TerrainTunnel,250},{P::TerrainYield,2}}).Ok());
    TestEqual(TEXT("旧预览半径不受影响"), Brush.RadiusCm(), 200.);
    Brush.Tune(World);
    const auto After = Terrain.PlanBrush(Brush, Start, -FVector::UpVector, 0);
    int32 Sum = 0;
    for (const auto Amount : After.Amounts) Sum += Amount;
    TestTrue(TEXT("新半径、深度和版本"), Brush.Revision == 1 && Brush.LengthM == 8. && Brush.RadiusCm() == 250.);
    TestTrue(TEXT("开凿范围增大且按实体采样计价"), After.Cut.Num() > Before.Cut.Num() && Sum == 2 * After.Cut.Num());
    TestTrue(TEXT("试算未改地形"), Terrain.GetChanges().IsEmpty() && Terrain.Rocks().IsEmpty());
    return true;
}
#endif
