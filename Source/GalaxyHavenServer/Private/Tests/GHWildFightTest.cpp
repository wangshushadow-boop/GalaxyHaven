#include "Planet/GHWildlife.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Combat/GHImpactEvent.h"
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
    const FTransform OtherPose(Origin + FVector(0,200,0));
    auto* Other = World->SpawnActorDeferred<AGHWildBeast>(AGHWildBeast::StaticClass(), OtherPose);
    ON_SCOPE_EXIT
    {
        for (AActor* Actor : TArray<AActor*>{Player, Controller, Beast, Other, Stage})
            if (IsValid(Actor)) Actor->Destroy();
    };
    if (!TestTrue(TEXT("创建测试场景"), Controller && Player && Stage && Beast && Other)) return false;
    Other->DefinitionId = 6102;
    Other->FinishSpawning(OtherPose);
    Controller->Possess(Player);
    Other->SetPhase(P::Windup, Player);
    TestTrue(TEXT("两种野兽分别锁定生命与伤害"), Beast->MonsterId() == 6101 && Beast->HealthLimit() == 80 &&
        Other->HealthLimit() == 120 && Other->BitePower() == 16);
    Other->SetPhase(P::Roam);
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
    auto* Floor = Box(Origin - FVector(0,0,100), FVector(3000,3000,10));
    Floor->ComponentTags.Add(TEXT("HomeSurface"));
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
        return Moves.Press(Id, Beast) && !Moves.Release(Id, Beast->Encounter(), Beast) &&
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
        Beast->Health() == Beast->HealthLimit() && Beast->BitePower() == 12);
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
    TestTrue(TEXT("同代次不能换目标松键"), Moves.Press(1, Beast) && !Moves.Release(1, 1, Other) &&
        !Moves.AuthorityFrame().PressId && Other->Health() == Other->HealthLimit());
    TestTrue(TEXT("松键时目标已离开范围"), Moves.Press(2,Beast));
    Player->SetActorLocation(Origin - FVector(2000,0,0));
    TestTrue(TEXT("越界松键不结算伤害"), !Moves.Release(2,1,Beast) && Beast->Health() == Beast->HealthLimit());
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
    const double Now = World->GetTimeSeconds();
    TestTrue(TEXT("回巢即可继续游荡，远程受伤后默认等十二秒才回血"), Beast->Phase() == P::Roam &&
        !Beast->Target() && Beast->Health() == 40 && Beast->HealAfter && *Beast->HealAfter == Now + 12.);
    Beast->HealAfter = Now + .01;
    Tick();
    TestEqual(TEXT("等待期间不回血"), Beast->Health(), 40);
    Beast->SetPhase(P::Return);
    Beast->RangedHit(*Player, Beast->GetActorLocation(), 20, 1, EGHImpactSource::Firearm,
        (Beast->GetActorLocation()-Player->GetActorLocation()).GetSafeNormal(), false);
    TestTrue(TEXT("单次中枪后短暂硬直"), Beast->StaggerEnd() > Now);
    AI->AdvancePush(Walker, Beast->StaggerEnd());
    Tick();
    TestTrue(TEXT("回程中枪重新追击并重算等待"), Beast->Phase() == P::Chase && Beast->Target() == Player &&
        Beast->Health() == 20 && Beast->HealAfter && *Beast->HealAfter == Now + 12.);

    Player->SetActorLocation(Origin - FVector(2800,0,0));
    Beast->HealAfter = Now;
    double Furthest = 0.;
    for (int32 I = 0; I < 110 && Beast->Phase() == P::Chase; ++I)
    {
        Tick();
        Furthest = FMath::Max(Furthest, FVector::Dist(Beast->GetActorLocation(), Walker.Home));
    }
    TestTrue(TEXT("射手退出领地后追击不越界，受阻后回巢"),
        Furthest > 2400. && Furthest <= 2600. && Beast->Phase() == P::Return);
    Tick();
    TestEqual(TEXT("等待到期但仍在追击或回程时不回血"), Beast->Health(), 20);
    Beast->SetActorLocation(Walker.Home);
    Tick();
    Tick();
    TestTrue(TEXT("回巢后每秒恢复四点，重复模拟不多回"), Beast->Phase() == P::Roam &&
        Beast->Health() == 24 && Beast->HealAfter && *Beast->HealAfter == Now + 1.);
    Tick();
    TestEqual(TEXT("同秒多次更新生命不变"), Beast->Health(), 24);
    Beast->CommitHit(*Player, 19, false);
    TestTrue(TEXT("混合战斗中近战也中断恢复"), Beast->HealAfter && *Beast->HealAfter == Now + 12.);
    Beast->SetActorLocation(Walker.Home);
    Beast->SetPhase(P::Return);
    Tick();
    for (int32 I = 0; I < 16; ++I)
    {
        Beast->HealAfter = Now;
        Tick();
    }
    TestTrue(TEXT("恢复不超过上限，满血清除计时"), Beast->Health() == Beast->HealthLimit() && !Beast->HealAfter);
    Beast->CommitHit(*Player, 40, false);
    Beast->SetActorLocation(Walker.Home);
    Beast->SetPhase(P::Return);
    Tick();
    TestEqual(TEXT("纯近战回巢仍回满"), Beast->Health(), Beast->HealthLimit());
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
    UGHWildlife::FWalker Pit;
    Pit.Beast = Other;
    Pit.Home = Origin + FVector(0,0,395);
    Other->SetActorLocationAndRotation(Pit.Home, FRotator(0,180,0));
    const auto PitTick = [&] { AI->Simulate(Pit, Players); };
    Player->SetActorLocation(Pit.Home + FVector(140,0,0));
    Other->SetPhase(P::Windup, Player);
    Other->PhaseStart -= 1.;
    const auto BeforeFall = Player->Health();
    PitTick();
    TestTrue(TEXT("失去支撑后逐步下落并取消扑咬"), Other->GetActorLocation().Z < Pit.Home.Z &&
        Other->GetActorLocation().Z > Origin.Z && Other->Phase() == P::Return && Player->Health() == BeforeFall);
    Player->SetActorLocation(Origin + FVector(1800,0,0));
    Other->PhaseStart -= 15.;
    for (int32 I = 0; I < 20; ++I) PitTick();
    const FVector Bottom = Origin - FVector(0,0,5);
    TestTrue(TEXT("回程超时仍在坑底，活体不能换点"), Other->GetActorLocation().Equals(Bottom,.1) &&
        Other->Phase() == P::Return && !AI->Place(Pit,0,nullptr));

    // 将坑底绕 X 轴倾斜 40 度，中心高度不变。脚下有支撑，周围各方向都不可迈步。
    Floor->SetWorldLocationAndRotation(Origin - FVector(0,0,90. + 10./FMath::Cos(FMath::DegreesToRadians(40.))),
        FRotator(0,0,40));
    Player->SetActorLocation(Origin + FVector(450,0,0));
    auto* Cover = Box(Origin + FVector(80,0,0), FVector(5,60,120));
    PitTick();
    TestTrue(TEXT("坑壁遮挡时不会穿墙索敌"), Other->Phase() == P::Return && !Other->Target());
    Cover->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    for (int32 I = 0; I < 20; ++I) PitTick();
    TestTrue(TEXT("回巢受阻仍可索敌，走不动时转向玩家并保持仇恨"), Other->Phase() == P::Chase &&
        Other->Target() == Player && Other->GetActorLocation().Equals(Bottom,.1) &&
        Other->GetActorForwardVector().X > .99 && Player->Health() == BeforeFall);
    Player->SetActorLocation(Origin + FVector(160,0,0));
    PitTick();
    TestTrue(TEXT("近身后重新预警"), Other->Phase() == P::Windup && Player->Health() == BeforeFall);
    Other->PhaseStart -= 1.;
    PitTick();
    const auto AfterBite = Player->Health();
    PitTick();
    TestTrue(TEXT("陡坡上原地扑咬只结算一次"), AfterBite < BeforeFall && Player->Health() == AfterBite &&
        Other->Phase() == P::Recover && Other->GetActorLocation().Equals(Bottom,.1));
    Pit.Home = Bottom + FVector(0,0,3000);
    Player->SetActorLocation(Origin + FVector(450,0,0));
    Other->PhaseStart -= 2.;
    PitTick();
    PitTick();
    TestTrue(TEXT("深坑超出领地后不追击远处玩家"), Other->Phase() == P::Return && !Other->Target());
    Player->SetActorLocation(Origin + FVector(160,0,0));
    PitTick();
    PitTick();
    TestTrue(TEXT("深坑内仍能原地自卫"), Other->Phase() == P::Windup && Other->Target() == Player &&
        Other->GetActorLocation().Equals(Bottom,.1));
    Other->CommitHit(*Player, 0, false);
    TestTrue(TEXT("分别采用各自怪物行的刷新时间"), Other->PhaseDuration == 18. && Beast->PhaseDuration == 12.);
    return true;
}
#endif
