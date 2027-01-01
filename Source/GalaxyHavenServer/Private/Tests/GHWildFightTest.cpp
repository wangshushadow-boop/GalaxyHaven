#include "Planet/GHWildlife.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AI/GHGuardController.h"
#include "AI/GHWildDecision.h"
#include "Combat/GHArrow.h"
#include "Combat/GHImpactEvent.h"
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
#include "Players/GHPlayerSession.h"
#include "Players/GHOnlineSession.h"
#include "Action/GHActorIntent.h"
#include "TimerManager.h"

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

    return GH::PlanetTests::OnStage(*this, *World, [this, World, AI](AGHHomeScene*, FVector Origin)
    {
        // 在星球外侧的临时平地推进实际模拟，用同一堵墙测试发现、扑咬和玩家攻击。
        auto* Controller = World->SpawnActor<APlayerController>();
        auto* Player = World->SpawnActor<AGHExplorerCharacter>(Origin, FRotator::ZeroRotator);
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
        auto* Session = NewObject<UGHPlayerSession>(Controller);
        Session->RegisterComponent();
        Session->RestorePlayer({});
        Controller->Possess(Player);
        Other->SetPhase(P::Windup, Player);
        const auto Counter = Other->CounterInput();
        TestTrue(TEXT("两种野兽分别锁定生命与伤害"), Beast->MonsterId() == 6101 && Beast->HealthLimit() == 80 &&
            Other->HealthLimit() == 120 && Counter.Power == 16 && !Counter.Practice);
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
        int32 GuardDamage = 0;
        {
            // 同帧只推进守卫动作和野兽模拟。没有候选玩家，野兽只能反击命中它的守卫。
            const auto Lane = Origin + FVector(0,1100,0);
            auto* Brain = World->SpawnActor<AGHGuardController>();
            auto* Guard = World->SpawnActor<AGHPlanetCharacter>(Lane, FRotator::ZeroRotator);
            auto* Wolf = World->SpawnActor<AGHWildBeast>(Lane + FVector(130,0,-5), FRotator(0,180,0));
            ON_SCOPE_EXIT
            {
                for (AActor* Actor : TArray<AActor*>{Wolf, Guard, Brain})
                    if (IsValid(Actor)) Actor->Destroy();
            };
            if (!TestTrue(TEXT("守卫反击场景就绪"), Brain && Guard && Wolf)) return false;
            Brain->Possess(Guard);
            Brain->Decide();
            auto& Sword = Guard->Actions();
            if (!TestTrue(TEXT("守卫自主起剑"), Sword.Current() == EGHMotion::Strike && Sword.AuthorityFrame().bSword))
                return false;
            const float Swing = (Sword.AuthorityFrame().DurationMs + 1) * .001f;
            TGuardValue<double> Clock(World->TimeSeconds, World->TimeSeconds + Swing);
            Sword.TickComponent(Swing, LEVELTICK_All, &Sword.PrimaryComponentTick);
            if (!TestTrue(TEXT("命中使野兽锁定守卫"), Wolf->Health() < Wolf->HealthLimit() &&
                Wolf->Phase() == P::Chase && Wolf->FocusedOn(*Guard))) return false;
            UGHWildlife::FWalker Duel;
            Duel.Beast = Wolf;
            Duel.Home = Wolf->GetActorLocation();
            const auto Step = [&] { AI->Simulate(Duel, {}); };
            const auto EndPhase = [&] { World->TimeSeconds = Wolf->PhaseStart + Wolf->PhaseDuration + .001; };
            const int32 Before = Guard->Health();
            World->TimeSeconds = FMath::Max(World->TimeSeconds, Wolf->StaggerEnd()) + .001;
            Step();
            if (!TestTrue(TEXT("野兽自行预警，未提前扣血"), Wolf->Phase() == P::Windup &&
                Wolf->FocusedOn(*Guard) && Guard->Health() == Before)) return false;
            EndPhase();
            Step();
            Step();
            const int32 After = Guard->Health();
            GuardDamage = Before - After;
            if (!TestTrue(TEXT("扑咬只伤害守卫一次并受护甲减伤"), Wolf->Phase() == P::Recover &&
                Guard->Hands().HasArmor() && GuardDamage > 0 && GuardDamage < Wolf->CounterInput().Power &&
                Player->Health() == 100)) return false;
            EndPhase();
            Step();
            Step();
            if (!TestTrue(TEXT("收招后再次预警同一守卫"), Wolf->Phase() == P::Windup && Wolf->FocusedOn(*Guard))) return false;
            World->TimeSeconds = Wolf->PhaseStart + Wolf->PhaseDuration - .01;
            Brain->Decide();
            if (!TestTrue(TEXT("预警结束前举剑"), Sword.Current() == EGHMotion::Guard && !Guard->RiposteReady())) return false;
            EndPhase();
            Step();
            if (!TestTrue(TEXT("守卫响应预警，招架第二次扑咬并获得反击机会"),
                Wolf->Phase() == P::Recover && Guard->Health() == After && Guard->RiposteReady())) return false;
        }
        auto* Wall = Box(Origin + FVector(100,0,0), FVector(8,150,140));
        UGHWildlife::FWalker Walker;
        Walker.Beast = Beast;
        Walker.Home = Beast->GetActorLocation();
        Walker.Steps = 100;
        Walker.Speed = 100.;
        TArray<AGHPlanetCharacter*> Players{Player};
        const auto Tick = [&] { AI->Simulate(Walker, Players); };
        auto& Moves = Player->Actions();
        {
            using namespace GH::AI;
            const auto Seed = AI->Random.GetCurrentSeed();
            const FVector Here = Beast->GetActorLocation();
            const int32 Health = Beast->Health();
            FWildObservation In;
            In.Beast = Beast;
            In.Encounter = Beast->Encounter();
            In.Seen = FGHActorIntent(*Player);
            const auto Acquire = DecideWild(In, {});
            TestTrue(TEXT("发现玩家只生成索敌意图"), Acquire.Op == EWildOp::Acquire &&
                Acquire.Target.Matches(*Player));

            In.Phase = P::Chase;
            In.Focus = *In.Seen;
            In.Seen.Reset();
            In.bCanPursue = true;
            TestTrue(TEXT("失去视线且无记忆时原地等待"), DecideWild(In, {}).Op == EWildOp::Hold);
            In.PursuitPoint = FVector::ZeroVector;
            const auto First = DecideWild(In, EGHWildChoice::Pursue);
            const auto Again = DecideWild(In, EGHWildChoice::Pursue);
            TestTrue(TEXT("重复决策能追踪世界原点，且不修改角色或消耗随机数"),
                First.Op == EWildOp::Approach && First.Reason == EWildReason::Tracking && First.Goal == EWildGoal::Point &&
                First.Point && First.Point->IsZero() && Again.Op == First.Op && Again.Point == First.Point &&
                Beast->GetActorLocation() == Here && Beast->Phase() == P::Roam && !Beast->Target() &&
                Beast->Health() == Health && Player->Health() == 100 && AI->Random.GetCurrentSeed() == Seed);
            const auto Retreat = DecideWild(In, EGHWildChoice::Withdraw);
            TestTrue(TEXT("撤退意图只切换回程阶段"), Retreat.Op == EWildOp::Return &&
                Retreat.Reason == EWildReason::Withdraw && Beast->Phase() == P::Roam);
            In.bVisible = true;
            TestTrue(TEXT("目击后才能寻找攻击站位"), DecideWild(In, EGHWildChoice::Pursue).Goal == EWildGoal::Bite);
            In.bCanPursue = false;
            In.bCanStartBite = true;
            TestTrue(TEXT("越过领地仍可近身自卫"), DecideWild(In, {}).Op == EWildOp::Warn);

            const auto Rejected = [&](const FWildIntent& Intent)
            {
                UGHWildlife::FStepContext Frame{Walker, *Beast, {}, World->GetTimeSeconds(), nullptr};
                Frame.SetPosition(Here);
                return AI->ExecuteWild(Frame, Intent) == EStep::Stale &&
                    Beast->Phase() == P::Roam && !Beast->Target() && !Walker.LostSteps &&
                    Beast->GetActorLocation() == Here && AI->Random.GetCurrentSeed() == Seed;
            };
            auto Stale = Acquire;
            ++Stale.Target.Life;
            TestTrue(TEXT("角色生命已变不再锁定"), Rejected(Stale));
            Stale = Acquire;
            ++Stale.Encounter;
            TestTrue(TEXT("野兽换代丢弃旧意图"), Rejected(Stale));
            Stale = Acquire;
            Stale.Beast = Other;
            TestTrue(TEXT("相同代次的另一只野兽不能代为执行"), Rejected(Stale));
            Stale = Acquire;
            Stale.From = P::Return;
            TestTrue(TEXT("起始阶段不符拒绝执行"), Rejected(Stale));
        }
        const auto Blocked = [&](int32 Id)
        {
            return Moves.Press(Id, Beast) && !Moves.Release(Id, Beast->Encounter(), Beast) &&
                !Moves.AuthorityFrame().PressId && Moves.Current() == EGHMotion::Idle;
        };
        {
            GH::AI::FWildCostStep Sample;
            TestTrue(TEXT("距离淘汰计入候选，不产生视线射线"), !Beast->HasSight(*Player, 1., &Sample.Sight) &&
                Sample.Sight.Candidates == 1 && Sample.Sight.Rays == 0);
            TGuardValue<GH::AI::FWildCostStep*> Window(AI->Cost, &Sample);
            Tick();
            TestTrue(TEXT("遮挡仍产生真实射线，巡游迈步分别扫掠整步和落点前方"), Sample.Sight.Candidates == 2 &&
                Sample.Sight.Rays == 1 && Sample.Sweeps == 2 && Walker.Steps == 99 && !Sample.Requests);
        }
        TestTrue(TEXT("遮挡阻止发现，超过近战距离不能命中"), Beast->Phase() == P::Roam && Blocked(101));
        Wall->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Tick();
        TestTrue(TEXT("视野内主动索敌"), Beast->Phase() == P::Chase && Beast->Target() == Player);
        for (int32 I = 0; I < 24 && Beast->Phase() == P::Chase; ++I) Tick();
        if (!TestTrue(TEXT("追近后先预警"), Beast->Phase() == P::Windup && Player->Health() == 100)) return false;
        TestTrue(TEXT("无遮挡时本轮预警可命中"), Beast->CheckBite(*Player) == EGHMissReason::None);
        Wall->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
        TestTrue(TEXT("途中出现遮挡立即取消威胁"), Beast->CheckBite(*Player) == EGHMissReason::Blocked);
        Beast->PhaseStart -= 1.;
        Tick();
        TestTrue(TEXT("预警后挡墙阻止双向伤害并进入收招"), Beast->Phase() == P::Recover && Player->Health() == 100 && Blocked(102) &&
            Beast->Health() == Beast->HealthLimit() && Beast->CounterInput().Power == 12);
        Beast->PhaseStart -= 2.;
        Tick();
        for (int32 I = 0; I < 14; ++I) Tick();
        TestTrue(TEXT("遮挡十四步仍保留原目标"), Walker.LostSteps == 14 &&
            Beast->Phase() == P::Chase && Beast->Target() == Player);
        Tick();
        TestTrue(TEXT("第十五步脱战并清除丢失计数"), !Walker.LostSteps && Beast->Phase() == P::Return && !Beast->Target());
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
        TestTrue(TEXT("同护甲玩家与守卫受到同等扑咬伤害，不重复扣血"), Player->Hands().HasArmor() &&
            100 - Hp == GuardDamage && Player->Health() == Hp && Beast->Phase() == P::Recover);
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
        const auto Hit = [&](AGHWildBeast& Target, int32 Power, EGHImpactSource Source)
        {
            FGHImpactEvent Event{FGHActionEpoch(*Player)};
            Event.Source = Source;
            Event.Encounter = Target.Encounter();
            return Target.Strike(*Player, Power, Event);
        };
        TestTrue(TEXT("非法攻击不改变生命或追击状态"), !Hit(*Beast, -1, EGHImpactSource::Arrow) &&
            Beast->Health() == Beast->HealthLimit() && !Beast->HealAfter && Beast->Phase() == P::Roam);
        TestTrue(TEXT("零伤害可结算"), Hit(*Beast, 0, EGHImpactSource::Arrow));
        TestTrue(TEXT("零伤害不触发追击或延迟回血"), Beast->Phase() == P::Roam && !Beast->HealAfter);
        Hit(*Beast, 40, EGHImpactSource::Arrow);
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
        Hit(*Beast, 5, EGHImpactSource::Melee);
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
        Hit(*Beast, 40, EGHImpactSource::Melee);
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
        Hit(*Beast, 40, EGHImpactSource::Arrow);
        Hit(*Beast, 40, EGHImpactSource::Arrow);
        TestFalse(TEXT("倒地后的重复伤害被拒绝"), Hit(*Beast, 40, EGHImpactSource::Arrow));
        TestFalse(TEXT("致死移除未完成的击退"),Beast->StaggerEnd()>0.);
        TestTrue(TEXT("击杀后旧射手和定时状态不带入下轮"), Beast->Phase() == P::Down && !Beast->Target() &&
            !Beast->ProvokedUntil && !Beast->HealAfter);

        // 在径向正上方放置兽体，两名玩家沿切线等距，第二人恰好踩在领地边界。
        const FVector Bottom = Origin - FVector(0,0,5);
        {
            auto* SecondController = World->SpawnActor<APlayerController>();
            auto* Second = World->SpawnActor<AGHExplorerCharacter>(Origin + FVector(0,500,100), FRotator::ZeroRotator);
            ON_SCOPE_EXIT
            {
                if (IsValid(SecondController)) SecondController->Destroy();
                if (IsValid(Second)) Second->Destroy();
            };
            if (!TestTrue(TEXT("创建第二名玩家"), SecondController && Second)) return false;
            SecondController->Possess(Second);
            Second->SetActorLocation(Bottom + FVector(0,500,0));
            Player->SetActorLocation(Bottom - FVector(0,500,0));
            Other->SetActorLocation(Bottom);
            UGHWildlife::FWalker Probe;
            Probe.Beast = Other;
            Probe.Home = Bottom - FVector(0,2100,0);
            AI->Simulate(Probe, {});
            TestTrue(TEXT("无候选时越过巡游半径只回巢"), Other->Phase() == P::Return && !Other->Target());
            AGHPlanetCharacter* Candidates[]{Player, Second};
            AI->Simulate(Probe, Candidates);
            TestTrue(TEXT("等距时选后一个可见玩家，含领地边界"), Other->Phase() == P::Chase && Other->Target() == Second);
            Second->SetActorLocation(Bottom + FVector(0,501,0));
            AI->Simulate(Probe, Candidates);
            TestTrue(TEXT("目标越界一厘米时终止远距离追击"), Other->Phase() == P::Return && !Other->Target());
            Second->SetActorLocation(Bottom + FVector(0,220,0));
            AI->Simulate(Probe, Candidates);
            AI->Simulate(Probe, Candidates);
            TestTrue(TEXT("恰在扑咬边界可预警"), Other->Phase() == P::Windup && Other->Target() == Second);
            const auto Warning = Other->TargetIntent();
            const int32 Before = Second->Health();
            SecondController->UnPossess();
            SecondController->Possess(Second);
            Other->PhaseStart -= Other->PhaseDuration;
            AI->Simulate(Probe, Candidates);
            if (!TestTrue(TEXT("角色与生命不变，重控后旧预警到期不能咬中"),
                Warning.Life == Second->Actions().Life() && !Warning.Current() && Other->Phase() == P::Return &&
                !Other->Target() && Second->Health() == Before)) return false;
            AI->Simulate(Probe, Candidates);
            AI->Simulate(Probe, Candidates);
            if (!TestTrue(TEXT("重新发现时只锁定当前控制期"), Other->Phase() == P::Windup &&
                Other->TargetIntent().Matches(*Second))) return false;
            // 保持同一角色和距离，仅令预警锁定的生命代次失效。
            ++Other->FocusEpoch.Life;
            Other->PhaseStart -= Other->PhaseDuration;
            AI->Simulate(Probe, Candidates);
            TestTrue(TEXT("旧预警到期不伤害新生命或转移给旁人"), Other->Phase() == P::Return &&
                !Other->Target() && Second->Health() == Before && Player->Health() == Hp);

            AI->Simulate(Probe, Candidates);
            AI->Simulate(Probe, Candidates);
            if (!TestTrue(TEXT("重新预警锁定近身玩家"), Other->Phase() == P::Windup && Other->Target() == Second))
                return false;
            const int32 LockedLife = ++Other->FocusEpoch.Life;
            Other->TryApplyMeleeReaction(*Player, Force);
            TestTrue(TEXT("旁人打断旧预警时不重新绑定目标生命"), Other->Phase() == P::Chase &&
                Other->TargetIntent().Life == LockedLife && Other->StaggerEnd() > Now);
            AI->Simulate(Probe, Candidates);
            TestTrue(TEXT("旧锁定在击退前失效并回巢"), Other->Phase() == P::Return &&
                !Other->Target() && !Other->StaggerEnd() && Second->Health() == Before);

            // 透明围栏挡住射手方向的全部步进，另一侧有可见的近身玩家。
            auto* Fence = Box(Bottom - FVector(0,65,0), FVector(250,4,140));
            Fence->SetCollisionResponseToChannel(ECC_Visibility, ECR_Ignore);
            if (!Hit(*Other, 1, EGHImpactSource::Arrow)) return false;
            AI->Simulate(Probe, Candidates);
            TestTrue(TEXT("受阻转向近身玩家不继承射手的位置或激怒时限"), Other->Target() == Second &&
                !Other->ProvokedUntil && Other->LastKnown && *Other->LastKnown == Second->GetActorLocation() &&
                !Probe.LostSteps && !Probe.Choice && !Probe.Navigation.Task);

            Fence->SetCollisionResponseToChannel(ECC_Visibility, ECR_Block);
            Probe.LostSteps = 14;
            Probe.Navigation.Task.Emplace().State.Set<GH::AI::FQueued>({0.});
            if (!Hit(*Other, 1, EGHImpactSource::Arrow)) return false;
            AI->Simulate(Probe, Players);
            TestTrue(TEXT("重新受击换人后只累计新射手的第一步丢失"), Other->Target() == Player &&
                Other->Phase() == P::Chase && Probe.LostSteps == 1 && !Probe.Navigation.Waiting());
            Fence->DestroyComponent();
            const FVector BeforeDrift = Other->GetActorLocation();
            auto& Task = Probe.Navigation.Task.Emplace();
            const auto* Game = World->GetGameState<AGHGalaxyGameState>();
            Task.Stamp = {AI->Scene, Game->Planet().Revision(), Game->Planet().Structures().Revision(),
                Other, Other->Encounter(), ++Probe.Navigation.LastRequestId,
                FGHActorIntent(*Player)};
            Task.Anchor = {GH::AI::EWildGoal::Bite, Player->GetActorLocation(), GH::Debug::Read(World, EGHParam::WildBite)};
            Task.HomeCm = Probe.Home;
            Task.LeashCm = GH::Debug::Read(World, EGHParam::WildLeash);
            Task.State.Set<GH::AI::FFollowing>({{Task.Anchor.CenterCm}});
            Player->SetActorLocation(Bottom - FVector(0,700,0));
            AI->Simulate(Probe, Players);
            TestTrue(TEXT("射手移出旧路径时保留最新目击，过期动作不修改丢失步数"),
                !Probe.Navigation.Task && Other->GetActorLocation().Equals(BeforeDrift) && Probe.LostSteps == 1 &&
                Other->LastKnown && *Other->LastKnown == Player->GetActorLocation());
            ++Other->FocusEpoch.Life;
            Other->SetPhase(P::Chase, Player);
            TestTrue(TEXT("同一角色换代也清除记忆"), !Other->LastKnown && !Other->ProvokedUntil);
            Other->HealAfter.Reset();
            Other->SetPhase(P::Roam);

            // 同一帧内只改变专服读到的毫秒数，手动唤醒目标，不驱动其它定时器。
            const double Epoch = FMath::CeilToDouble(World->GetTimeSeconds()) + .00025;
            TGuardValue<double> Clock(World->TimeSeconds, Epoch);
            const auto At = [&](int32 Ms) { World->TimeSeconds = Epoch + Ms * .001; };
            auto* Poisoned = World->SpawnActor<AGHWildBeast>(Bottom + FVector(500,0,0), FRotator::ZeroRotator);
            if (!TestNotNull(TEXT("创建毒箭目标"), Poisoned)) return false;
            int32 Defeats = 0, DirectHits = 0;
            FGHActorIntent Winner;
            ON_SCOPE_EXIT
            {
                Poisoned->DirectHit.Unbind();
                Poisoned->Defeated.Unbind();
                Poisoned->Destroy();
            };
            Poisoned->DirectHit.BindLambda([&](AGHWildBeast&, const FGHActorAuthority&) { ++DirectHits; });
            Poisoned->Defeated.BindLambda([&](AGHWildBeast&, const FGHActorAuthority& Killer, double)
            {
                ++Defeats;
                Winner = Killer.Actor;
                TestTrue(TEXT("本地测试角色可击败野兽但没有在线收益资格"),
                    !GH::Players::FindDefeatRecipient(Killer, World));
            });
            const FGHArrowEffect Poison{FGHArrowEffect::EKind::Poison, 3, 3000, 1000, 2};
            int32 Shot = 0;
            const int32 Full = Poisoned->HealthLimit();
            const auto Shoot = [&](AGHPlanetCharacter& Shooter, int32 Power = 1)
            {
                Poisoned->RangedHit(Shooter, Poisoned->GetActorLocation(), Power, ++Shot, EGHImpactSource::Arrow,
                    FVector::ForwardVector, false, Poison);
            };
            const auto ResetTarget = [&]
            {
                At(0);
                TestTrue(TEXT("目标开启新生命"), Poisoned->RenewLife(Full));
                Poisoned->HealAfter.Reset();
                Poisoned->SetPhase(P::Roam);
                DirectHits = Defeats = 0;
                Winner = {};
            };
            const auto Idle = [&]
            {
                return Poisoned->Poisons.IsEmpty() && !World->GetTimerManager().TimerExists(Poisoned->PoisonTimer);
            };
            const auto DamageAt = [&](int32 Ms)
            {
                At(Ms);
                Poisoned->AdvancePoison();
                return Full - Poisoned->Health();
            };
            Shoot(*Player, 0);
            TestTrue(TEXT("没有实伤不附毒"), Idle() && !DirectHits);
            Shoot(*Player);
            TestTrue(TEXT("首箭只扣直击并启动定时器"), Poisoned->Health() == Full - 1 &&
                Poisoned->Poisons.Num() == 1 && World->GetTimerManager().TimerExists(Poisoned->PoisonTimer));
            const int32 PreviousLife = Poisoned->Encounter();
            TestTrue(TEXT("非法上限不清除当前生命的伤害和毒跳"), !Poisoned->RenewLife(0) &&
                Poisoned->Encounter() == PreviousLife && Poisoned->Health() == Full - 1 && !Idle());
            ResetTarget();
            FGHImpactEvent Expired{FGHActionEpoch(*Player)};
            Expired.Encounter = PreviousLife;
            TestTrue(TEXT("新生命清理毒跳和连击，不接受上一代的命中"), Idle() && !Poisoned->RangedChain &&
                Poisoned->Encounter() == PreviousLife + 1 && !Poisoned->Strike(*Player, 10, Expired) &&
                Poisoned->Health() == Full && !DirectHits);
            Shoot(*Player);
            TestEqual(TEXT("同刻仍允许刷新"), DamageAt(1000), 1);
            TestEqual(TEXT("第一跳"), DamageAt(1001), 4);
            TestEqual(TEXT("旧唤醒不重复扣血"), DamageAt(1001), 4);
            TestEqual(TEXT("第二跳"), DamageAt(2001), 7);
            TestTrue(TEXT("截止点不跳且停表"), DamageAt(3000) == 7 && Idle() && DirectHits == 1);

            for (bool bLargeStep : {false, true})
            {
                ResetTarget();
                Shoot(*Player);
                At(1500);
                Shoot(*Player);
                TestEqual(TEXT("刷新前先补原来的一层"), Full - Poisoned->Health(), 5);
                if (!bLargeStep)
                {
                    TestEqual(TEXT("刷新保留第二跳"), DamageAt(2001), 11);
                    TestEqual(TEXT("延长后第三跳"), DamageAt(3001), 17);
                    TestEqual(TEXT("延长后第四跳"), DamageAt(4001), 23);
                }
                TestTrue(TEXT("分步和大步结清相同且不追加直击"), DamageAt(4500) == 23 && Idle() && DirectHits == 2);
            }

            ResetTarget();
            Shoot(*Second);
            At(1000);
            Second->CancelActions();
            TestTrue(TEXT("射手会话失效时清除同刻毒跳"), Idle() && DamageAt(1001) == 1 && !Defeats);
            Shoot(*Player, Full - 4);
            At(2002);
            Shoot(*Second, Full);
            Poisoned->AdvancePoison();
            TestTrue(TEXT("毒跳先于下一支致命箭结算，不补记贡献或重复击败"), DirectHits == 2 && Defeats == 1 && Winner.Current() == Player &&
                Poisoned->Phase() == P::Down && !Poisoned->Health() && Idle());

            ResetTarget();
            TestTrue(TEXT("击败换代后旧唤醒无效"), DamageAt(0) == 0 && Idle());
            Shoot(*Player);
            Shoot(*Second);
            At(1000);
            Shoot(*Player);
            Shoot(*Player);
            if (!TestTrue(TEXT("同刻刷新先叠层，每名射手独立封顶"), Poisoned->Poisons.Num() == 2 &&
                Poisoned->Poisons[0].Stacks == 2 && Poisoned->Poisons[1].Stacks == 1 && Poisoned->Health() == Full - 4))
                return false;
            const auto SecondSource = Poisoned->Poisons[1].Source;
            const auto HealAt = Poisoned->HealAfter;
            TestTrue(TEXT("双来源同刻跳伤，不重复推迟回血或改变仇恨"), DamageAt(1001) == 13 &&
                DirectHits == 4 && Poisoned->HealAfter == HealAt && Poisoned->Target() == Player);
            Poisoned->HitPoints = 6;
            At(2001);
            const FVector Ray = (Other->GetActorLocation() - Poisoned->GetActorLocation()).GetSafeNormal();
            const FVector RayStart = Poisoned->GetActorLocation() - Ray * 150.;
            double Distance = 0.;
            FHitResult Surface;
            TestTrue(TEXT("射线途经未安装区块时不能预览命中"),
                !GH::Archery::Trace(*Second, RayStart, Ray, 10000., 40., Distance) && !Defeats);
            TestTrue(TEXT("预览首个目标不提交旧跳"),
                GH::Archery::Trace(*Second, RayStart, Ray, 800., 40., Distance) == Poisoned && !Defeats);
            auto* FirstAlive = GH::Archery::TraceShot(SecondSource, {}, RayStart, Ray, 800., 40., Distance, Surface);
            TestTrue(TEXT("按实例顺序毒死前排后重查射线，后排才是首个有效目标"),
                FirstAlive == Other && !Surface.bBlockingHit && Winner.Current() == Player && Defeats == 1 && DirectHits == 4 && Idle());

            // 单目标、双来源每秒各一跳，仅测专服唤醒、结算和重新排期。
            ResetTarget();
            TArray<double, TInlineAllocator<100>> Costs;
            int32 Damage = 0;
            for (int32 I = 0; I < 100; ++I)
            {
                At(0);
                Poisoned->ApplyPoison(FGHArrowSource(*Player), Poison);
                Poisoned->ApplyPoison(FGHArrowSource(*Second), Poison);
                At(1001);
                const double Begin = FPlatformTime::Seconds();
                Poisoned->AdvancePoison();
                Costs.Add((FPlatformTime::Seconds() - Begin) * 1e6);
                Damage += Full - Poisoned->Health();
                Poisoned->HitPoints = Full;
                Poisoned->ClearPoison();
            }
            Costs.Sort();
            TestTrue(TEXT("双来源每秒各一跳，清除后无计时器"), Damage == 600 && Idle());
            UE_LOG(LogTemp, Display, TEXT("ServerPoison samples=100 active=2 ticks_per_second=2 median_us=%.3f p95_us=%.3f timers_after=%d"),
                (Costs[49] + Costs[50]) * .5, Costs[94], int32(World->GetTimerManager().TimerExists(Poisoned->PoisonTimer)));

            ResetTarget();
            Shoot(*Second);
            Shoot(*Player);
            At(2000);
            SecondController->UnPossess();
            TestTrue(TEXT("失控前结清双方旧跳，只撤销离场者同刻及以后的伤害"),
                Full - Poisoned->Health() == 8 && Poisoned->Poisons.Num() == 1 && DamageAt(2001) == 11 &&
                DamageAt(3000) == 11 && Idle() && DirectHits == 2);

            // 在致命直击登记后、击败通知前重绑，不能按回调返回时的控制者补全击杀归属。
            for (auto* NextOwner : {Controller, SecondController})
            {
                ResetTarget();
                const FGHActorIntent Original(*Player);
                Poisoned->DirectHit.BindLambda([&, NextOwner](AGHWildBeast&, const FGHActorAuthority& Source)
                {
                    ++DirectHits;
                    TestTrue(TEXT("直击保留原操作者"), Source.Current() == Player);
                    Controller->UnPossess();
                    NextOwner->Possess(Player);
                });
                TestTrue(NextOwner == Controller ? TEXT("同人重绑不恢复击杀资格") : TEXT("新接管者不继承击杀资格"),
                    Hit(*Poisoned, Full, EGHImpactSource::Melee) && FGHActorIntent::From(NextOwner).Current() == Player &&
                    Player->Actions().Life() == Original.Life && Winner == Original && !Winner.Current() &&
                    !Poisoned->Health() && Poisoned->Phase() == P::Down && DirectHits == 1 && Defeats == 1);
            }
            Controller->Possess(Player);
        }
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
        TestTrue(TEXT("回程超时仍在坑底，活体不能换点"), Other->GetActorLocation().Equals(Bottom,.1) &&
            Other->Phase() == P::Return && !AI->TryRespawn(Pit));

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
        Hit(*Other, Other->Health(), EGHImpactSource::Melee);
        TestTrue(TEXT("分别采用各自怪物行的刷新时间"), Other->PhaseDuration == 18. && Beast->PhaseDuration == 12.);
        return true;
    });
}
#endif
