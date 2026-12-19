#include "Planet/GHWildlife.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Components/BoxComponent.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Planet/GHHomeScene.h"
#include "Planet/GHPlanetCharacter.h"
#include "Planet/GHWildBeast.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHWildFightTest, "GalaxyHaven.Server.WildFight",
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHWildFightTest::RunTest(const FString&)
{
    using P = EGHWildPhase;
    UWorld* World = nullptr;
    for (const auto& Context : GEngine->GetWorldContexts())
        if (Context.World() && Context.World()->GetNetMode() == NM_DedicatedServer) World = Context.World();
    if (!TestNotNull(TEXT("专用服世界"), World)) return false;
    auto* AI = World->GetSubsystem<UGHWildlife>();
    if (!TestNotNull(TEXT("野怪服务"), AI)) return false;

    // 在星球外侧的临时平地推进实际模拟，用同一堵墙测试发现、扑咬和玩家攻击。
    const FVector Origin = GH::Planet::HomeCenter + FVector(0,0,30000);
    auto* Controller = World->SpawnActor<APlayerController>();
    auto* Player = World->SpawnActor<AGHPlanetCharacter>(Origin, FRotator::ZeroRotator);
    auto* Stage = World->SpawnActor<AActor>();
    auto* Beast = World->SpawnActor<AGHWildBeast>(Origin + FVector(750,0,-5), FRotator(0,180,0));
    auto* Other = World->SpawnActor<AGHWildBeast>(Origin + FVector(0,200,0), FRotator::ZeroRotator);
    ON_SCOPE_EXIT
    {
        for (AActor* Actor : TArray<AActor*>{Player, Controller, Beast, Other, Stage})
            if (IsValid(Actor)) Actor->Destroy();
    };
    if (!TestTrue(TEXT("创建测试场景"), Controller && Player && Stage && Beast && Other)) return false;
    Controller->Possess(Player);
    const auto Box = [Stage](FVector Point, FVector Extent)
    {
        auto* Shape = NewObject<UBoxComponent>(Stage);
        Shape->InitBoxExtent(Extent);
        Shape->SetWorldLocation(Point);
        Shape->SetCollisionObjectType(ECC_WorldStatic);
        Shape->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
        Shape->SetCollisionResponseToAllChannels(ECR_Block);
        Shape->RegisterComponent();
        return Shape;
    };
    Box(Origin - FVector(0,0,100), FVector(3000,3000,10))->ComponentTags.Add(TEXT("HomeSurface"));
    auto* Wall = Box(Origin + FVector(100,0,0), FVector(8,150,140));
    UGHWildlife::FWalker Walker;
    Walker.Beast = Beast;
    Walker.Home = Beast->GetActorLocation();
    Walker.Steps = 100;
    Walker.Speed = 100.;
    TArray<AGHPlanetCharacter*> Players{Player};
    const auto Tick = [&] { AI->Simulate(Walker, Players); };
    auto& Moves = Player->Actions();
    const auto Blocked = [&](int32 Id)
    {
        return Moves.Press(Id, *Beast) && !Moves.Release(Id, Beast->Encounter(), *Beast) &&
            !Moves.AuthorityFrame().PressId && Moves.Current() == EGHMotion::Idle;
    };
    Tick();
    TestTrue(TEXT("遮挡阻止发现，超过近战距离不能命中"), Beast->Phase() == P::Roam && Blocked(101));
    Wall->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Tick();
    TestTrue(TEXT("视野内主动索敌"), Beast->Phase() == P::Chase && Beast->Target() == Player);
    for (int32 I = 0; I < 24 && Beast->Phase() == P::Chase; ++I) Tick();
    if (!TestTrue(TEXT("追近后先预警"), Beast->Phase() == P::Windup && Player->Health() == 100)) return false;
    Wall->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
    Beast->PhaseStart -= 1.;
    Tick();
    TestTrue(TEXT("预警后挡墙阻止双向伤害"), Player->Health() == 100 && Blocked(102) &&
        Beast->Health() == AGHWildBeast::MaxHealth);
    Beast->PhaseStart -= 2.;
    Tick();
    for (int32 I = 0; I < 15; ++I) Tick();
    TestTrue(TEXT("丢失视线后脱战"), Beast->Phase() == P::Return && !Beast->Target());
    for (int32 I = 0; I < 32 && Beast->Phase() == P::Return; ++I) Tick();
    TestTrue(TEXT("回到原领地继续游荡"), Beast->Phase() == P::Roam &&
        FVector::Dist(Beast->GetActorLocation(), Walker.Home) < 160.);
    Wall->DestroyComponent();
    Tick();
    for (int32 I = 0; I < 24 && Beast->Phase() == P::Chase; ++I) Tick();
    Beast->PhaseStart -= 1.;
    Tick();
    const auto Hp = Player->Health();
    Tick();
    TestTrue(TEXT("一次扑咬只扣一次血"), Hp < 100 && Player->Health() == Hp && Beast->Phase() == P::Recover);
    TestTrue(TEXT("同代次不能换目标松键"), Moves.Press(1, *Beast) && !Moves.Release(1, 1, *Other) &&
        !Moves.AuthorityFrame().PressId && Other->Health() == AGHWildBeast::MaxHealth);
    TestTrue(TEXT("松键时目标已离开范围"), Moves.Press(2,*Beast));
    Player->SetActorLocation(Origin - FVector(2000,0,0));
    TestTrue(TEXT("越界松键不结算伤害"), !Moves.Release(2,1,*Beast) && Beast->Health() == AGHWildBeast::MaxHealth);
    Tick();
    TestTrue(TEXT("拉远后立即失去目标"), Beast->Phase() == P::Return && !Beast->Target());

    // 在同一块平地重放箭伤，手动推进两个截止时刻，不依赖测试机帧率。
    Beast->SetActorLocation(Walker.Home);
    Player->SetActorLocation(Origin - FVector(1450,0,0));
    Tick();
    Beast->CommitHit(*Player, Beast->Health(), true);
    TestTrue(TEXT("零伤害不触发追击或延迟回血"), Beast->Phase() == P::Roam && !Beast->HealAfter);
    Beast->CommitHit(*Player, 40, true);
    Tick();
    TestTrue(TEXT("二十二米外中箭后朝射手追击"), Beast->Phase() == P::Chase && Beast->Target() == Player &&
        Beast->GetActorLocation().X < Walker.Home.X && Beast->Health() == 40);
    Beast->ProvokedUntil = World->GetTimeSeconds();
    Tick();
    Tick();
    TestTrue(TEXT("仇恨过期后回巢，回血宽限仍有效"), Beast->Phase() == P::Return && !Beast->Target() &&
        Beast->Health() == 40);
    Beast->CommitHit(*Player, 20, true);
    Tick();
    TestTrue(TEXT("回程中箭重新追击"), Beast->Phase() == P::Chase && Beast->Target() == Player &&
        Beast->Health() == 20);

    Player->SetActorLocation(Origin - FVector(2800,0,0));
    double Furthest = 0.;
    for (int32 I = 0; I < 110 && Beast->Phase() == P::Chase; ++I)
    {
        Tick();
        Furthest = FMath::Max(Furthest, FVector::Dist(Beast->GetActorLocation(), Walker.Home));
    }
    TestTrue(TEXT("射手退出领地后追击不越界，受阻后回巢"),
        Furthest > 2400. && Furthest <= 2600. && Beast->Phase() == P::Return);
    Beast->SetActorLocation(Walker.Home);
    Beast->HealAfter = World->GetTimeSeconds();
    Tick();
    TestTrue(TEXT("回血宽限到期且已经回巢才恢复"), Beast->Phase() == P::Roam &&
        Beast->Health() == Beast->HealthLimit() && !Beast->Target());
    // 同一专服时间推进控制曲线，避免用 Sleep 掩盖跨步和多人重复控制。
    Player->SetActorLocation(Walker.Home - FVector(140,0,0));
    Beast->SetPhase(P::Windup, Player);
    FGHMeleeControl Force{400,120,650,15,false};
    Beast->TryApplyMeleeReaction(*Player,Force);
    TestTrue(TEXT("弱击不取消预警"), Beast->Phase()==P::Windup && !Beast->StaggerEnd());
    Force.bInterrupt = true;
    Beast->TryApplyMeleeReaction(*Player,Force);
    const double Start = Beast->Push.Started;
    TestTrue(TEXT("强击立即打断预警"), Beast->Phase()==P::Chase && Beast->StaggerEnd()>Start);
    const auto BeforePush = Beast->GetActorLocation();
    const FVector Facing = Beast->GetActorForwardVector();
    TestTrue(TEXT("半程处于硬直"),AI->AdvancePush(Walker,Start+.2));
    TestTrue(TEXT("控制结束仅补余量"),!AI->AdvancePush(Walker,Start+.41));
    const double Travel = FVector::Dist(BeforePush,Beast->GetActorLocation());
    TestTrue(TEXT("切线击退保留朝向"),Travel>115 && Travel<125 && Facing.Dot(Beast->GetActorForwardVector())>.99);
    Beast->TryApplyMeleeReaction(*Player,Force);
    TestFalse(TEXT("保护期间不能连控"),Beast->StaggerEnd()>0.);
    Beast->Push.GuardUntil=0.;
    Beast->SetActorLocation(Walker.Home);
    auto* Stop = Box(Walker.Home + FVector(100,0,0), FVector(8,100,140));
    Beast->TryApplyMeleeReaction(*Player,Force);
    AI->AdvancePush(Walker,Start+1.);
    TestTrue(TEXT("击退遇墙停在可行点"),FVector::Dist(Walker.Home,Beast->GetActorLocation())<50.);
    Stop->DestroyComponent();
    Beast->Push.GuardUntil=0.;
    Beast->TryApplyMeleeReaction(*Player,Force);
    Beast->CommitHit(*Player, 40, true);
    Beast->CommitHit(*Player, 0, true);
    TestFalse(TEXT("致死移除未完成的击退"),Beast->StaggerEnd()>0.);
    TestTrue(TEXT("击杀后旧射手和定时状态不带入下轮"), Beast->Phase() == P::Down && !Beast->Target() &&
        !Beast->ProvokedUntil && !Beast->HealAfter);
    return true;
}
#endif
