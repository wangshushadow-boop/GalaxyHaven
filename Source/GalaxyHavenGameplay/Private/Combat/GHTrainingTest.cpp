#include "Combat/GHTrainingBeast.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Abilities/GHAbilities.h"
#include "Abilities/GHSkillCatalog.h"
#include "AbilitySystemComponent.h"
#include "Combat/GHBeastAI.h"
#include "Combat/GHCombatDamage.h"
#include "Components/BoxComponent.h"
#include "Debug/GHDebug.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/RootMotionSource.h"
#include "Inventory/GHInventoryComponent.h"
#include "Players/GHPlayerSession.h"
#include "Misc/AutomationTest.h"
#include "Tests/GHPlanetTestStage.h"
#include "Tests/GHCombatTargetProbe.h"
#include "Misc/CommandLine.h"
#include "Misc/ScopeExit.h"
#include "StateTree.h"
#include "StateTreeExecutionContext.h"
#include "TimerManager.h"
#include "Planet/GHPlanetCharacter.h"
#include "Planet/GHPlanetMovement.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHTrainingTest, "GalaxyHaven.Server.TrainingFight",
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHTrainingTest::RunTest(const FString&)
{
    using GH::Skills::DefaultDash;
    UWorld* World = nullptr;
    for (const auto& Context : GEngine->GetWorldContexts())
    {
        if (Context.World() && Context.World()->GetNetMode() == NM_DedicatedServer)
        {
            World = Context.World();
            break;
        }
    }
    if (!TestNotNull(TEXT("需要专用服世界"), World)) return false;

    // 普攻三段、重击两端和穿卸护甲，分别检查存活、刚好击倒、溢出和已倒地。
    struct FSingleHit { int32 Power, Armor, Damage; };
    constexpr FSingleHit Cases[]{
        {20, 0, 20}, {25, 0, 25}, {35, 0, 35}, {30, 0, 30}, {60, 0, 60}, {12, 0, 12}, {12, 2, 10}
    };
    for (const auto& [Power, Armor, Damage] : Cases)
    {
        using namespace gametools::combat;
        for (const int32 Hp : {120, Damage, 1, 0})
        {
            const int32 Applied = FMath::Min(Damage, Hp);
            FGHImpactEvent Event;
            const auto Hit = GH::Combat::ResolveHit(Event, Hp, {Power, Armor}).hit;
            TestTrue(FString::Printf(TEXT("单击对照 威力=%d 护甲=%d 生命=%d"), Power, Armor, Hp),
                Hit == StrikeResult{HitStatus::Success, Damage, 0, Applied, {Hp - Applied}, false, Hp > 0 && Applied == Hp} &&
                Event.Applied == Applied && !Event.Absorbed && Event.bDowned == Hit.downed_now);
        }
    }
    {
        using namespace gametools::combat;
        FGHImpactEvent Event;
        const Defense Guard{false, true, false, true, 20};
        const Impact Attack{false, true, 8, 5000};
        const auto Block = GH::Combat::ResolveHit(Event, 10, {12, 2}, Guard, Attack);
        TestTrue(TEXT("同一结算叠加护甲和格挡，反馈使用实伤"), Block.outcome == DefenseOutcome::Blocked &&
            Block.stamina_after == 12 && Block.hit.after.hp == 5 && Event.Applied == 5 && !Event.bDowned);
        const auto Invalid = GH::Combat::ResolveHit(Event, 10, {-1}, Guard, Attack);
        TestTrue(TEXT("无效输入不扣体力、生命或覆盖命中反馈"), Invalid.hit.status == HitStatus::InvalidInput &&
            Invalid.stamina_after == 20 && Invalid.hit.after.hp == 10 && Event.Applied == 5);
    }

    // 在共享星球的外侧搭一个临时平面，独立验证真正的属性集、能力和服务端命中校验。
    return GH::PlanetTests::OnStage(*this, *World, [this, World](AGHHomeScene*, FVector Position)
    {
        auto* Player = World->SpawnActor<APlayerController>();
        auto* Walker = World->SpawnActor<AGHExplorerCharacter>(Position, FRotator::ZeroRotator);
        auto* Camp = World->SpawnActor<AGHFieldStation>();
        AActor* Stage = World->SpawnActor<AActor>();
        ON_SCOPE_EXIT
        {
            if (IsValid(Camp))
            {
                if (IsValid(Camp->Beast)) Camp->Beast->Destroy();
                Camp->Destroy();
            }
            if (IsValid(Walker)) Walker->Destroy();
            if (IsValid(Player)) Player->Destroy();
            if (IsValid(Stage)) Stage->Destroy();
        };
        if (!TestTrue(TEXT("创建临时测试角色和营地"), Player && Walker && Stage && Camp)) return false;

        const auto AddBox = [Stage](const FVector& Center, const FVector& Extent)
        {
            auto* Box = NewObject<UBoxComponent>(Stage);
            Box->InitBoxExtent(Extent);
            Box->SetWorldLocation(Center);
            Box->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
            Box->SetCollisionResponseToAllChannels(ECR_Block);
            Box->RegisterComponent();
            return Box;
        };
        auto* Floor = AddBox(Position - FVector(0,0,102), FVector(1200,1200,10));
        Floor->ComponentTags.Add(TEXT("HomeSurface"));
        Player->Possess(Walker);
        if (!TestTrue(TEXT("服务端已控制"), Walker->GetController() == Player && Walker->Health() == 100 &&
            Walker->Stamina() == 100 && !Walker->KnowsDash(DefaultDash))) return false;
        TestTrue(TEXT("无效编号和野外物种召唤失败不占用营地"),
            Camp->SummonBeast(*Walker, 0) == EGHResult::Missing &&
            Camp->SummonBeast(*Walker, 6101) == EGHResult::Missing && !Camp->Beast);
        const auto Rebind = [&] { Player->UnPossess(); Player->Possess(Walker); };
        {
            TWeakObjectPtr<AActor> Pending;
            const auto Hook = World->AddOnActorPreSpawnInitialization(FOnActorSpawned::FDelegate::CreateLambda(
                [&](AActor* Actor)
                {
                    if (!Actor->IsA<AGHTrainingBeast>()) return;
                    Pending = Actor;
                    Rebind();
                }));
            const auto Status = Camp->SummonBeast(*Walker, GH::Monsters::DefaultMonster);
            World->RemoveOnActorPreSpawnInitialization(Hook);
            if (!TestTrue(TEXT("召唤中重控撤销训练兽，不占用遭遇号"), Status == EGHResult::Stale &&
                !Camp->Beast && !Pending.IsExplicitlyNull() && !Pending.IsValid())) return false;
        }
        if (!TestTrue(TEXT("营地首次召唤"),
            Camp->SummonBeast(*Walker, GH::Monsters::DefaultMonster) == EGHResult::Success)) return false;
        auto* Beast = Camp->Beast.Get();
        if (!TestNotNull(TEXT("训练兽选择可见地表"), Beast)) return false;
        if (!TestTrue(TEXT("专用服启动状态树且已有目标不能重复召唤"),
            Beast->Brain && Beast->IsActorTickEnabled() && Beast->Encounter() == 1 &&
            Camp->SummonBeast(*Walker, GH::Monsters::DefaultMonster) == EGHResult::Already && Camp->Beast == Beast)) return false;
        // 专服夹具明确站在拳击范围内，实际召唤与移动仍由双端键鼠用例覆盖。
        Beast->SetActorLocation(Position + FVector(135,0,0));
        GH::Combat::FSightStats Rays;
        TestTrue(TEXT("跨区视线未就绪不得穿墙，已加载近处正常检测"),
            !Beast->HasSightFrom(Position + FVector(12000., 0., 0.), *Walker, 15000., &Rays) &&
            Rays.Candidates == 1 && !Rays.Rays && Beast->HasSight(*Walker, 200., &Rays) && Rays.Rays == 1);
        Player->SetControlRotation(FRotator::ZeroRotator);
        // 固定世界时钟，仅平移测试帧的起点，覆盖帧率无法稳定命中的毫秒边界。
        using GH::Melee::EStage;
        using M = EGHMotion;
        auto& Moves = Walker->Actions();
        const int64 Time = Moves.Now();
        auto& Frame = Moves.Authoritative;
        // 让预输入走真实会话和角色校验。各例只平移本次动作的时间戳，不推进整个世界。
        auto* Session = NewObject<UGHPlayerSession>(Player);
        Session->RegisterComponent();
        Session->RestorePlayer({});
        Session->EnterCamp(*Camp);
        auto* Movement = CastChecked<UGHPlanetMovement>(Walker->GetCharacterMovement());
        Movement->SetMovementMode(MOVE_Walking);
        const auto CastDash = [Walker, World](int32 Id, bool* Exhausted = nullptr)
        {
            const auto* Skill = GH::Skills::Resolve(World, Id);
            return Skill && Walker->TryDash(FGHActorAuthority(*Walker), *Skill, Exhausted);
        };
        const auto ResetMelee = [&]
        {
            Moves.Clear();
            Beast->HitPoints = Beast->HealthLimit();
            Beast->Participants.Reset();
        };
        int32 PressGeneration = 0;
        const auto PressFor = [&](int32 Id, int64 Age)
        {
            if (!Moves.Press(Id, Beast)) return false;
            PressGeneration = Beast->Encounter();
            Frame.PressedMs = Time - Age;
            return true;
        };
        const auto Contact = [&]
        {
            Moves.AdvanceMelee(Frame.StartedMs + Frame.EndMs);
        };
        const auto Release = [&](int32 Id)
        {
            const int32 Before = Frame.Instance;
            const int32 Health = Beast->Health();
            if (!Moves.Release(Id, PressGeneration, Beast)) return false;
            if (Before != Frame.Instance)
            {
                TestEqual(TEXT("起手本身不结算"), Beast->Health(), Health);
                Moves.AdvanceMelee(Frame.StartedMs + Frame.BeginMs);
                TestEqual(TEXT("左侧切片不含接触点"), Beast->Health(), Health);
                Contact();
            }
            return true;
        };
        const auto Tap = [&](int32 Id) { return PressFor(Id, 0) && Release(Id); };
        struct FSample { int64 Age; EStage Tier; int32 Damage; };
        for (const auto& [Age, Tier, Damage] : TArray<FSample>{
            {0,EStage::Tap,20}, {199,EStage::Tap,20}, {200,EStage::Light,35}, {599,EStage::Light,44},
            {600,EStage::Heavy,45}, {800,EStage::Heavy,50}, {1199,EStage::Heavy,59},
            {1200,EStage::Full,60}, {3499,EStage::Full,60}, {3500,EStage::Full,60}, {10000,EStage::Full,60}})
        {
            ResetMelee();
            if (!TestTrue(TEXT("按下成功"), PressFor(8, Age))) return false;
            const bool bCharged = Tier != EStage::Tap;
            float Phase = -1.f;
            const auto Motion = Moves.Current(&Phase);
            TestTrue(FString::Printf(TEXT("按住 %lld 毫秒不自动出招"), Age),
                Frame.Timing.Stage(Age) == Tier && (!bCharged || Moves.Power(true) == Damage) &&
                Motion == (bCharged ? M::Charge : M::Idle) &&
                FMath::IsNearlyEqual(Phase, bCharged ? FMath::Min(1.f, float(Age) / Frame.Timing.FullMs) : 0.f) &&
                Beast->Health() == 120 && Moves.HeldMs() == Age);
            TestTrue(FString::Printf(TEXT("松开 %lld 毫秒只结算一次"), Age),
                Release(8) && !Release(8) && !Frame.PressId && !Frame.QueuedId &&
                Beast->Health() == 120 - Damage && Moves.Current() == (bCharged ? M::Heavy : M::Strike));
        }

        ResetMelee();
        const float WalkSpeed = Movement->GetMaxSpeed();
        if (!TestTrue(TEXT("按住至满蓄后"), PressFor(1, 3499))) return false;
        Moves.TickMelee();
        TestTrue(TEXT("满蓄限速且不自动出手"), Frame.PressId == 1 && Beast->Health() == 120 &&
            FMath::IsNearlyEqual(Movement->GetMaxSpeed(), WalkSpeed * .5f));
        --Frame.PressedMs;
        Moves.TickMelee();
        TestTrue(TEXT("持续按住保持满蓄，主动取消后恢复移速，迟到松键无效"),
            Frame.PressId == 1 && Moves.Current() == M::Charge && Moves.ChargePercent() == 100 &&
            Moves.CancelPress(1) && !Release(1) &&
            Movement->GetMaxSpeed() == WalkSpeed && Tap(2) && Beast->Health() == 100);

        for (const int32 Gap : {300,449,450,579,580})
        {
            ResetMelee();
            if (!TestTrue(TEXT("连段首击"), Tap(1))) return false;
            Frame.StartedMs = Time - Gap;
            const auto Preview = Moves.View();
            TestTrue(FString::Printf(TEXT("间隔 %d 毫秒时提示与实际段数一致"), Gap),
                Preview.ActiveCombo() == (Gap < 450 ? 1 : 0) && Preview.bComboWindow == (Gap < 580) &&
                Preview.NextLightStep == (Gap < 580 ? 2 : 1) &&
                Tap(2) && Moves.View().ActiveCombo() == Preview.NextLightStep && Beast->Health() == (Gap < 580 ? 75 : 80));
        }
        ResetMelee();
        for (int32 Hit = 1; Hit <= 4; ++Hit)
        {
            if (Hit > 1) Frame.StartedMs = Time - (Hit == 4 ? 450 : 300);
            const int32 Remaining[] = {100,75,40,20};
            TestTrue(FString::Printf(TEXT("第 %d 次出手的伤害和段数"), Hit), Tap(Hit) &&
                Moves.View().ActiveCombo() == (Hit == 4 ? 1 : Hit) && Beast->Health() == Remaining[Hit - 1]);
        }

        // 平移动作和缓存的绝对时刻，保持松手时长不变。
        const auto AdvanceQueueBy = [&](int64 Elapsed)
        {
            Frame.StartedMs -= Elapsed;
            Frame.ExpiresMs -= Elapsed;
            Moves.Queued.PressedMs -= Elapsed;
            Moves.Queued.ReadyMs -= Elapsed;
        };
        // 第一击在 0 毫秒出手，第二击在指定时刻松开。将动作和缓存一同平移到第 300 毫秒。
        const auto QueueAt = [&](int32 At)
        {
            ResetMelee();
            if (!Tap(1)) return false;
            Frame.StartedMs = Time - At;
            if (!Tap(2) || Frame.QueuedId != 2 || Frame.ExpiresMs != Time + (300-At) + 220 || Beast->Health() != 100)
                return false;
            AdvanceQueueBy(300 - At);
            return true;
        };
        for (const int32 At : {0,80,81,299})
        {
            if (!TestTrue(TEXT("提前轻点只缓存"), QueueAt(At))) return false;
            Moves.TickMelee();
            Contact();
            Moves.TickMelee();
            TestTrue(FString::Printf(TEXT("第 %d 毫秒预输入，在接招窗口只执行一次"), At),
                !Frame.QueuedId && Frame.OriginPress == 2 && Beast->Health() == 75);
        }
        if (!TestTrue(TEXT("准备过期预输入"), QueueAt(80))) return false;
        AdvanceQueueBy(220);
        TestFalse(TEXT("缓存到期当帧在执行前已不可见"), Moves.View().bHasBuffer);
        Moves.TickMelee();
        TestTrue(TEXT("缓存到期优先于补发"), !Frame.QueuedId && Frame.OriginPress == 1 && Beast->Health() == 100);
        if (!TestTrue(TEXT("旧轻点排队期间再次按下"), QueueAt(100) && PressFor(3, 199))) return false;
        TestTrue(TEXT("仅取消旧缓存时保留新按压及其时钟"), Moves.View().bHasBuffer && Moves.CancelPress(2) &&
            !Moves.View().bHasBuffer && !Frame.QueuedId && !Frame.ExpiresMs && Frame.PressId == 3 && Moves.HeldMs() == 199);
        if (!TestTrue(TEXT("准备同时取消按压与缓存"), QueueAt(100) && PressFor(3, 199))) return false;
        TestTrue(TEXT("取消最新按压时一并撤销旧缓存"), Moves.CancelPress(3) &&
            !Frame.PressId && !Frame.PressedMs && !Frame.QueuedId && !Frame.ExpiresMs && !Moves.View().bHasBuffer);
        if (!TestTrue(TEXT("等待连段窗口时再次按下"), QueueAt(100) && PressFor(3, 50))) return false;
        TestTrue(TEXT("同一时刻新轻点先于更新抵达，仍只执行较早的轻点"), Release(3) && !Frame.PressId &&
            !Frame.QueuedId && Frame.OriginPress == 2 && Beast->Health() == 75);
        if (!TestTrue(TEXT("缓存后按住满二百毫秒"), QueueAt(100) && PressFor(3, 200))) return false;
        TestFalse(TEXT("达到轻蓄门槛后旧轻点在执行前已不可见"), Moves.View().bHasBuffer);
        Moves.TickMelee();
        TestTrue(TEXT("新长按替换旧轻点，收招前松手只排队"), !Frame.QueuedId && Release(3) &&
            !Frame.PressId && Frame.QueuedId == 3 && Frame.Combo == 1 && Beast->Health() == 100);
        AdvanceQueueBy(150);
        Moves.TickMelee();
        Contact();
        TestTrue(TEXT("重击沿用松手时的两百毫秒，等待不增加威力"), !Frame.QueuedId &&
            Frame.Motion == M::Heavy && Frame.OriginPress == 3 && Beast->Health() == 65);

        // 前一刀从缓存出手时，下一次按压可能已经开始。两次按压都按实际起点判段。
        auto* Bag = NewObject<UGHInventoryComponent>(Player);
        Bag->RegisterComponent();
        Bag->RestorePlayer({});
        if (!TestTrue(TEXT("装备长剑"), Walker->Hands().SetHeldEntry(GH::Pack::EEntry::Sword))) return false;
        for (const int32 Offset : {-60, 0})
        {
            ResetMelee();
            if (!TestTrue(TEXT("长剑重击首段"), PressFor(1, 200) && Release(1) && Frame.Combo == 1)) return false;
            Frame.StartedMs = Time - 200 - Offset;
            if (!TestTrue(TEXT("第二次重击提前松手"), PressFor(2, 200) && Release(2) && Frame.QueuedId == 2)) return false;
            const int64 End = Frame.StartedMs + Frame.DurationMs;
            Moves.AdvanceMeleeInputs(Frame.StartedMs + Frame.ComboOpenMs + 20);
            if (Offset < 0)
            {
                TestEqual(TEXT("上一刀前按下的重击必须等收招"), Frame.QueuedId, 2);
                Moves.AdvanceMeleeInputs(End + 20);
            }
            TestTrue(TEXT("按下时刻决定续段，排队不增加威力或抬剑进度"), Frame.OriginPress == 2 &&
                Frame.Combo == (Offset < 0 ? 1 : 2) && !Frame.SwordWind && Moves.Active.Power == 35);
        }
        Walker->Hands().SetHeldEntry(GH::Pack::EEntry::Empty);
        Bag->DestroyComponent();

        if (!TestTrue(TEXT("准备缓存中途失去目标"), QueueAt(100))) return false;
        {
            TGuardValue<int32> NextLife(Beast->Generation, Beast->Encounter() + 1);
            Moves.TickMelee();
        }
        TestTrue(TEXT("目标换代后缓存作废"), !Frame.QueuedId && Frame.Combo == 1 && Beast->Health() == 100);

        {
            auto* NextTarget = World->SpawnActor<AGHCombatTargetProbe>(Position + FVector(135,40,0), FRotator::ZeroRotator);
            if (!TestNotNull(TEXT("独立的下一次按压目标"), NextTarget)) return false;
            ON_SCOPE_EXIT { NextTarget->Destroy(); };
            if (!TestTrue(TEXT("缓存第二拳时按向另一目标"), QueueAt(0) && Moves.Press(3, NextTarget))) return false;
            // 模拟两次按下之间调参。新按压仍在轻点档，不能改动第二拳的目标或威力。
            Frame.PressedMs = Time - 230;
            Moves.PressRules.Timing.LightMs = Frame.Timing.LightMs = 250;
            Moves.PressRules.Damage[1] = Moves.PressRules.Damage[2] = 41;
            Moves.TickMelee();
            TestTrue(TEXT("第二拳沿用旧快照，保留下一次按压的时钟和分档"),
                Frame.OriginPress == 2 && Frame.PressId == 3 && !Frame.QueuedId && Frame.Timing.LightMs == 250 &&
                Moves.HeldMs() == 230 && Moves.Active.Target.Get() == Beast && Moves.Active.Power == 25);
            if (!TestTrue(TEXT("新轻点在第二拳出手后入队"), Moves.Release(3, NextTarget->Encounter(), NextTarget) &&
                Frame.QueuedId == 3 && !Frame.PressId)) return false;
            AdvanceQueueBy(300);
            Moves.TickMelee();
            TestTrue(TEXT("跨过第二拳接触窗再向另一目标出第三拳"), Beast->Health() == 75 &&
                Frame.OriginPress == 3 && Frame.Combo == 3 && Frame.Motion == M::Strike &&
                Moves.Active.Target.Get() == NextTarget && Moves.Active.Power == 41);
            Contact();
            Contact();
            TestTrue(TEXT("两类目标各按对应威力结算一次"), Beast->Health() == 75 && NextTarget->Health() == 79);

            if (!TestTrue(TEXT("再次排队后换目标按下"), QueueAt(100) && Moves.Press(3, NextTarget))) return false;
            {
                TGuardValue<int32> NextLife(Beast->Generation, Beast->Encounter() + 1);
                Moves.TickMelee();
            }
            TestTrue(TEXT("旧目标换代只撤缓存，新目标仍可出手"), !Frame.QueuedId && Frame.PressId == 3 &&
                Beast->Health() == 100 && Moves.Release(3, NextTarget->Encounter(), NextTarget) &&
                Moves.Active.Target.Get() == NextTarget && Frame.OriginPress == 3);
            Contact();
        }
        if (!TestTrue(TEXT("缓存后目标移出距离"), QueueAt(100))) return false;
        const FVector Near = Beast->GetActorLocation();
        Beast->SetActorLocation(Position + FVector(1501,0,0));
        AdvanceQueueBy(-1);
        Moves.TickMelee();
        TestTrue(TEXT("接招前一毫秒仍保留缓存"), Frame.QueuedId == 2 && Frame.OriginPress == 1);
        AdvanceQueueBy(1);
        Moves.TickMelee();
        Beast->SetActorLocation(Near);
        Moves.TickMelee();
        TestTrue(TEXT("接招时复核距离，移回也不补发"), !Frame.QueuedId && Frame.OriginPress == 1 &&
            !Moves.Active.Instance && Beast->Health() == 100);

        for (const bool bHeavy : {false,true})
        {
            ResetMelee();
            if (!TestTrue(TEXT("打断测试先结算一次命中"), PressFor(1, bHeavy ? 800 : 0) && Release(1))) return false;
            Frame.StartedMs = Time - (bHeavy ? 359 : 179);
            TestFalse(TEXT("打断前一毫秒"), Moves.Allows(M::Roll));
            --Frame.StartedMs;
            TestTrue(TEXT("打断窗口左端"), Moves.Allows(M::Roll));
            Moves.InterruptForEvade();
            TestTrue(TEXT("翻滚不撤销已结算的伤害"), Moves.Current() == M::Idle &&
                Beast->Health() == (bHeavy ? 70 : 100));
        }
        ResetMelee();
        if (!TestTrue(TEXT("蓄力中翻滚获准"), PressFor(1, 800) && Moves.Allows(M::Roll))) return false;
        Moves.InterruptForEvade();
        TestTrue(TEXT("本步先翻滚后松键不迟发"), !Release(1) && !Frame.PressId && !Frame.QueuedId &&
            Beast->Health() == 120 && Movement->GetMaxSpeed() == WalkSpeed);
        TestTrue(TEXT("未学疾步被拒后仍能释放"), PressFor(2, 800) && !CastDash(DefaultDash) &&
            Release(2) && Beast->Health() == 70);

        for (const int32 At : {400,900})
        {
            ResetMelee();
            if (!TestTrue(TEXT("首击后再次按住"), Tap(1) && PressFor(2, At - 100))) return false;
            Frame.StartedMs = Time - At;
            TestTrue(TEXT("旧请求和重复按下不改变新按压"), !Moves.CancelPress(1) && !Release(1) &&
                !Moves.Press(2,Beast) && !Moves.Press(3,Beast) && Moves.HeldMs() == At - 100);
            if (At == 400)
                TestTrue(TEXT("收招中释放可取消已缓存的重击"), Release(2) && !Frame.PressId && Frame.QueuedId == 2 &&
                    Moves.CancelPress(2) && !Frame.QueuedId && Moves.View().ActiveCombo() == 1 && Beast->Health() == 100);
            else
            {
                TestTrue(TEXT("收招后按原始八百毫秒结算"), Release(2) && Beast->Health() == 50 && Moves.Current() == M::Heavy);
                Frame.StartedMs = Time - 650;
                TestTrue(TEXT("重击后从第一段重开"), Tap(3) && Moves.View().ActiveCombo() == 1 && Beast->Health() == 30);
            }
        }
        ResetMelee();
        TestTrue(TEXT("主动取消后松手无效"), PressFor(1, 800) && Moves.CancelPress(1) && !Release(1) &&
            Beast->Health() == 120);
        if (!TestTrue(TEXT("准备松键前目标刷新"), PressFor(2, 800))) return false;
        {
            TGuardValue<int32> NextLife(Beast->Generation, Beast->Encounter() + 1);
            TestTrue(TEXT("目标刷新时终止匹配按压"), !Release(2) && !Frame.PressId &&
                Beast->Health() == 120 && Beast->Participants.IsEmpty());
        }
        if (!TestTrue(TEXT("准备松键前离开范围"), PressFor(3, 800))) return false;
        const FVector Spawn = Beast->GetActorLocation();
        Beast->SetActorLocation(Position + FVector(1501,0,0));
        TestTrue(TEXT("超出十五米不伤害、不登记贡献"), !Release(3) && !Frame.PressId &&
            Beast->Health() == 120 && Beast->Participants.IsEmpty());
        Beast->SetActorLocation(Spawn);
        Moves.Clear();
        // 只推进这只兽的实际状态树，不推进世界时钟或直接调用反击、刷新。
        using Phase = EGHBeastPhase;
        const auto Advance = [Beast](int32 Steps)
        {
            for (int32 Step = 0; Step < Steps; ++Step) Beast->Tick(.1f);
        };
        const auto Until = [Beast, Advance](Phase Target)
        {
            for (int32 Step = 0; Step < 40 && Beast->Phase() != Target; ++Step) Advance(1);
            return Beast->Phase() == Target;
        };
        const FVector Midpoint = (Position + Beast->GetActorLocation()) * .5;
        auto* Wall = AddBox(Midpoint, FVector(10,100,150));
        Advance(2);
        TestTrue(TEXT("遮挡时无法索敌"), Beast->Phase() == Phase::Idle && !Beast->Focus.IsValid());
        TestTrue(TEXT("松开时遮挡也要清掉按压"), Moves.Press(12,Beast) && !Moves.Release(12,1,Beast) && !Frame.PressId);
        TestTrue(TEXT("墙体遮挡不扣血也不占攻击间隔"), !Tap(13) && Beast->Health() == 120);
        Wall->DestroyComponent();
        Advance(30);
        TestTrue(TEXT("围观触发警戒，不触发伤害和参战资格"), Beast->Phase() == Phase::Alert &&
            Beast->Focus.Get() == Walker && Beast->Participants.IsEmpty() && Beast->Counterattacks() == 0);
        TestTrue(TEXT("无按压编号或旧编号不能凭空起招"), !Release(19) && !Release(61) &&
            !Release(60) && Walker->Actions().Current() == EGHMotion::Idle && Beast->Health() == 120);
        TestTrue(TEXT("未知编号不授予也不回退到默认技能"), !Walker->GrantSkill(0) && !CastDash(0) &&
            !Walker->KnowsDash(0) && Walker->Stamina() == 100);
        TestTrue(TEXT("未学拒绝，学习只授予一次"), !CastDash(DefaultDash) && Walker->GrantSkill(DefaultDash) &&
            !Walker->GrantSkill(DefaultDash) && Walker->KnowsDash(DefaultDash));
        const AGHTrainingBeast::FParticipant Prior{FGHActorAuthority(*Walker), true};
        FGHSessionSnapshot Saved;
        Session->ReleasePlayer(Saved);
        Saved.Journal.Skills.RecordLearning(DefaultDash);
        Session->RestorePlayer(MoveTemp(Saved));
        TestTrue(TEXT("同一角色换绑会话后旧预警失效，新命中仍能成为反击目标"),
            Prior.Credit.Actor.Current() == Walker && !Prior.Resolve(World->GetTimeSeconds()).Character &&
            AGHTrainingBeast::FParticipant{FGHActorAuthority(*Walker), true}.Resolve(World->GetTimeSeconds()).Character == Walker);
        Player->UnPossess();
        Player->Possess(Walker);
        Walker->GetCharacterMovement()->SetMovementMode(MOVE_Walking);
        // 只对本次接管后的实际命中发出预警，旧控制期的反击不能用于验证疾步闪避。
        TestTrue(TEXT("一次命中，重复请求不得再次扣血"), Tap(14) && !Release(14) &&
            Beast->Health() == 100 && Beast->Encounter() == 1);
        TestTrue(TEXT("受击后进入预警"), Until(Phase::Windup));
        Advance(7);
        TestTrue(TEXT("预警阶段不提前结算"), Beast->Phase() == Phase::Windup && Walker->Health() == 100);
        Moves.Clear();
        TestTrue(TEXT("重绑使用技能簿内的疾步"), Session->State().Skills.Knows(DefaultDash) &&
            Walker->KnowsDash(DefaultDash) && CastDash(DefaultDash) &&
            Frame.SkillId == DefaultDash && Frame.DurationMs == 250 && Walker->DashCooldownMs(DefaultDash) > 0 &&
            Walker->Stamina() == 75 && !CastDash(DefaultDash) && Walker->Stamina() == 75);
        TestTrue(TEXT("疾步期间免伤但计入一次出招"), Until(Phase::Strike) && Beast->Counterattacks() == 1 &&
            Walker->Health() == 100);
        const bool bVariants = FParse::Param(FCommandLine::Get(), TEXT("GHSkillVariantTest"));
        constexpr int32 Quick = 3091, Overload = 3092;
        if (bVariants)
        {
            TestTrue(TEXT("同类技能分别授予，已学技能不能重复授予"), !Walker->KnowsDash(Quick) &&
                Walker->GrantSkill(Quick) && Walker->KnowsDash(Quick) && !Walker->GrantSkill(Quick) &&
                Walker->GrantSkill(Overload) && Walker->KnowsDash(DefaultDash));
            TestTrue(TEXT("疾步动作未结束时禁止另一技能插入且不扣费"), !CastDash(Quick) &&
                Walker->Stamina() == 75 && !Walker->DashCooldownMs(Quick) && Frame.SkillId == DefaultDash);
        }
        Moves.Clear();
        bool bExhausted = false;
        if (bVariants)
        {
            if (!TestTrue(TEXT("技能测试预先进入蓄力"), PressFor(81,800) && Moves.Current() == M::Charge)) return false;
            TestTrue(TEXT("资源不足不打断蓄力、不收费、不触发冷却"), !CastDash(Overload,&bExhausted) &&
                bExhausted && Moves.Current() == M::Charge && Walker->Stamina() == 75 && !Walker->DashCooldownMs(Overload));
            if (!TestTrue(TEXT("轻步可在疾步冷却中打断蓄力，迟到松手无效"), CastDash(Quick,&bExhausted) &&
                !bExhausted && Frame.Motion == M::Dash && Frame.SkillId == Quick && Frame.DurationMs == 200 &&
                !Frame.PressId && !Release(81) && Walker->Stamina() == 60)) return false;
            TestTrue(TEXT("两个已提交的冷却独立，未提交的技能无冷却"),
                FMath::Abs(Walker->DashCooldownMs(DefaultDash) - 2000) <= 1 && FMath::Abs(Walker->DashCooldownMs(Quick) - 3000) <= 1 &&
                !Walker->DashCooldownMs(Overload));
            // 整段测试不推进世界，刚施放的根运动仍在添加队列中。
            const auto& Sources = Movement->CurrentRootMotion.PendingAddRootMotionSources;
            if (!TestTrue(TEXT("轻步创建恒力根运动"), !Sources.IsEmpty() && Sources.Last().IsValid() &&
                Sources.Last()->GetScriptStruct() == FRootMotionSource_ConstantForce::StaticStruct())) return false;
            const auto Dash = StaticCastSharedPtr<FRootMotionSource_ConstantForce>(Sources.Last());
            TestTrue(TEXT("轻步位移使用本次配置速度和动作时长"), FMath::IsNearlyEqual(Dash->Force.Size(),1200.) &&
                FMath::IsNearlyEqual(Dash->Duration,Frame.DurationMs / 1000.f));
            Moves.Clear();
            TestTrue(TEXT("打断移除根运动，不返还消耗或重置冷却，再次施放不重复扣费"),
                Dash->Status.HasFlag(ERootMotionSourceStatusFlags::MarkedForRemoval) && !Frame.SkillId &&
                !CastDash(Quick,&bExhausted) && !bExhausted && Walker->Stamina() == 60 && Walker->DashCooldownMs(Quick) > 0);
        }
        auto* System = Walker->GetAbilitySystemComponent();
        FGameplayEffectQuery Cooldown;
        Cooldown.EffectDefinition = UGHDashCooldown::StaticClass();
        System->RemoveActiveEffects(Cooldown);
        System->SetNumericAttributeBase(UGHVitals::GetStaminaAttribute(), 24);
        TestTrue(TEXT("差一个体力时既不扣费也不触发冷却"), !CastDash(DefaultDash,&bExhausted) &&
            bExhausted && Walker->Stamina() == 24 && Walker->DashCooldownMs(DefaultDash) == 0);
        TestTrue(TEXT("出招后进入硬直并再次预警"), Until(Phase::Recover) && Until(Phase::Windup));
        auto& Step = CastChecked<UGHPlanetMovement>(Walker->GetCharacterMovement())->Step;
        Step.Start(EGHTraversal::Roll, FGHMoveRules{});
        Step.Elapsed = Step.Duration * .5f;
        TestTrue(TEXT("翻滚中段免伤且保留参战资格"), Until(Phase::Strike) && Beast->Counterattacks() == 2 &&
            Walker->Health() == 100 && Beast->Participants.Num() == 1);
        Step.Elapsed = Step.Duration * .9f;
        TestTrue(TEXT("翻滚末尾可被命中，护甲减免两点"), Until(Phase::Windup) && Until(Phase::Strike) &&
            Walker->Health() == 90);
        Step = {};
        Walker->Hands().SetWorn(0, false);
        TestTrue(TEXT("卸甲后不再减免"), Until(Phase::Windup) && Until(Phase::Strike) && Walker->Health() == 78);
        TestTrue(TEXT("准备脱战"), Until(Phase::Windup));
        Wall = AddBox(Midpoint, FVector(10,100,150));
        Advance(15);
        TestTrue(TEXT("预警期间遮挡会取消反击并脱战"), Beast->Phase() == Phase::Idle &&
            Beast->Counterattacks() == 4 && Walker->Health() == 78 && Beast->Participants.IsEmpty());
        Wall->DestroyComponent();
        TestTrue(TEXT("重新出手后恢复仇恨"), Tap(15) && Until(Phase::Windup));
        Walker->Actions().Clear();
        TestTrue(TEXT("准备蓄力"), Walker->Actions().Press(1, Beast));
        System->SetNumericAttributeBase(UGHVitals::GetHealthAttribute(), 1);
        TestTrue(TEXT("过量反击只倒地一次并清空仇恨和蓄力"), Until(Phase::Strike) && Walker->Health() == 0 &&
            Beast->Participants.IsEmpty() && !Tap(16) && Walker->Actions().Current() == EGHMotion::Idle);
        Walker->ReturnToLanding();
        Advance(35);
        TestTrue(TEXT("安全落点恢复生命，不再自动反击"), Walker->Health() == 100 && Walker->KnowsDash(DefaultDash) &&
            Beast->Counterattacks() == 5);
        Walker->SetActorRotation((Beast->GetActorLocation() - Walker->GetActorLocation()).Rotation());
        TestTrue(TEXT("第三轮出手后开始预警"), Tap(17) && Beast->Health() == 60 && Until(Phase::Windup));
        Moves.Clear();
        TestTrue(TEXT("不能冒用另一编号松开蓄力"), PressFor(18,200) && !Release(60) &&
            Beast->Health() == 60 && Moves.Current() == M::Charge);
        TestTrue(TEXT("两百毫秒按真实持时结算"), Release(18) && Beast->Health() == 25 &&
            Moves.Current() == M::Heavy);
        Moves.Clear();
        TestTrue(TEXT("再次重击击败训练兽"), PressFor(19,600) && Release(19));
        Moves.Clear();
        TestTrue(TEXT("致命伤立即抢占预警，倒地期间拒绝命中"), Beast->Phase() == Phase::Down &&
            Beast->Health() == 0 && Beast->Participants.IsEmpty() && !Tap(16));
        Advance(79);
        TestTrue(TEXT("倒地未满八秒不反击也不提前刷新"), Beast->Health() == 0 &&
            Beast->Counterattacks() == 5 && Beast->Encounter() == 1);
        Advance(3);
        TestTrue(TEXT("状态树刷新并清空仇恨"), Beast->Encounter() == 2 && Beast->Health() == 120 &&
            Beast->Participants.IsEmpty() && Beast->Phase() == Phase::Alert);
        if (FParse::Param(FCommandLine::Get(), TEXT("GHQuestVariantTest")))
        {
            constexpr int32 Variant = 6091;
            constexpr int32 Original = GH::Monsters::DefaultMonster;
            TestTrue(TEXT("无效编号、野外物种和重复召唤不更换营地遭遇"),
                !Beast->ChangeMonster(0) && !Beast->ChangeMonster(6101) && !Beast->ChangeMonster(Original) &&
                Beast->MonsterId() == Original && Beast->Encounter() == 2 && Beast->Health() == 120);
            if (!TestTrue(TEXT("空闲时换成巡猎兽，旧按压不能命中新代次"), PressFor(22, 200) &&
                Beast->ChangeMonster(Variant) && Beast->MonsterId() == Variant && Beast->Encounter() == 3 &&
                Beast->HealthLimit() == 80 && !Release(22) && Beast->Health() == 80 && !Frame.PressId)) return false;
            if (!TestTrue(TEXT("受击后不能抢占现场或清空贡献"), Tap(23) && !Beast->ChangeMonster(Original) &&
                Beast->Participants.Num() == 1 && Beast->Health() == 60 && Beast->Encounter() == 3)) return false;
            Moves.Clear();
            TestTrue(TEXT("反击按巡猎兽预警时的威力结算"), Until(Phase::Windup) &&
                Beast->Warning && Beast->CounterInput().Power == 5 && Until(Phase::Strike) && Walker->Health() == 95);
            if (!TestTrue(TEXT("倒地期间不能切换怪物提前刷新"), PressFor(24, 1200) && Release(24) &&
                Beast->Phase() == Phase::Down && !Beast->ChangeMonster(Original) && Beast->Encounter() == 3)) return false;
            Moves.Clear();
            Advance(79);
            TestTrue(TEXT("巡猎兽倒地阶段保留怪物编号"), Beast->Health() == 0 && Beast->MonsterId() == Variant);
            Advance(3);
            if (!TestTrue(TEXT("重生仍用原模板，换回默认目标继续递增代次"), Beast->Health() == 80 &&
                Beast->Encounter() == 4 && Beast->Participants.IsEmpty() && Beast->ChangeMonster(Original) &&
                Beast->Health() == 120 && Beast->Encounter() == 5)) return false;
            System->SetNumericAttributeBase(UGHVitals::GetHealthAttribute(), 100);
        }
        {
            // 临时目标只测命中后的归属和反击。实际箭矢飞行与委托进度由双端 ArcheryParty 验证。
            auto* Distant = World->SpawnActor<AGHTrainingBeast>(Position + FVector(2000,0,0), FRotator::ZeroRotator);
            if (!TestNotNull(TEXT("远程训练目标"), Distant)) return false;
            TGuardValue<TObjectPtr<AGHTrainingBeast>> SwapTarget(Camp->Beast, Distant);
            int32 Defeats = 0, Awards = 0;
            const auto Handle = AGHTrainingBeast::Defeated.AddLambda([&](AGHTrainingBeast& Target,
                const TArray<FGHActorAuthority>& Members)
            {
                if (&Target == Distant)
                {
                    ++Defeats;
                    Awards += Members.Num();
                }
            });
            ON_SCOPE_EXIT
            {
                AGHTrainingBeast::Defeated.Remove(Handle);
                Distant->Destroy();
                System->SetNumericAttributeBase(UGHVitals::GetHealthAttribute(), 100);
            };
            const auto Ranged = [&](int32 Damage, EGHImpactSource Source = EGHImpactSource::Arrow)
            {
                auto Event = FGHImpactEvent::Contact(*Walker, *Distant, Source, Distant->GetActorLocation(), FVector::ForwardVector);
                TestTrue(TEXT("远程直击只按实际伤害登记贡献"), Distant->Strike(*Walker, Damage, Event));
            };
            const auto Run = [&](int32 Steps)
            {
                for (int32 I = 0; I < Steps; ++I) Distant->Tick(.1f);
            };
            Run(2);
            TestTrue(TEXT("远处围观不触发警戒，不能从远处挥剑"), Distant->Phase() == Phase::Idle &&
                !Distant->CanReach(*Walker));
            Ranged(20);
            Run(4);
            TestTrue(TEXT("二十米箭伤触发远程反击预警"), Distant->Phase() == Phase::Windup &&
                Distant->Warned.Num() == 1 && Walker->Health() == 100);
            Wall = AddBox(Position + FVector(1000,0,0), FVector(10,100,150));
            Run(13);
            TestTrue(TEXT("躲在墙后取消预警，保留箭矢贡献"), Distant->Counterattacks() == 0 &&
                Distant->Participants.Num() == 1 && Distant->Targets.IsEmpty() && Walker->Health() == 100);
            Wall->DestroyComponent();
            Run(14);
            if (!TestTrue(TEXT("射手重现后须完整预警再反击"), Distant->Counterattacks() == 1 &&
                Walker->Health() < 100 && Distant->Participants.Num() == 1)) return false;
            Distant->Participants[0].RangedUntil = World->GetTimeSeconds();
            Run(1);
            TestTrue(TEXT("贡献截止时移出参与者"), Distant->Participants.IsEmpty() && Distant->Targets.IsEmpty());
            Ranged(20, EGHImpactSource::Firearm);
            if (!TestEqual(TEXT("枪击重新登记一次"), Distant->Participants.Num(), 1)) return false;
            TestTrue(TEXT("枪击按远程贡献计时"), !Distant->Participants[0].bMelee &&
                Distant->Participants[0].RangedUntil > World->GetTimeSeconds());
            Distant->Participants[0].RangedUntil = World->GetTimeSeconds() + .1;
            Ranged(20);
            TestTrue(TEXT("再次命中刷新时限且不重复登记"), Distant->Participants.Num() == 1 &&
                Distant->Participants[0].RangedUntil > World->GetTimeSeconds() + 1.);
            const auto StrikeNear = [&](int32 Id)
            {
                Distant->SetActorLocation(Position + FVector(135,0,0));
                Walker->SetActorRotation((Distant->GetActorLocation() - Walker->GetActorLocation()).Rotation());
                const int32 Before = Distant->Health();
                if (!Moves.Press(Id,Distant) || !Moves.Release(Id,Distant->Encounter(),Distant)) return false;
                Contact();
                return Distant->Health() == Before - 20;
            };
            const auto& Shooter = Distant->Participants[0];
            const double UntilArrow = Shooter.RangedUntil;
            const FVector Center = Distant->GetActorLocation();
            const double DistanceSq = FVector::DistSquared(Walker->GetActorLocation(), Center);
            TestTrue(TEXT("远程贡献按致命伤原定时刻结算，包含半径边界，不含到期时刻"),
                Shooter.Resolve(UntilArrow - .001, &Center, DistanceSq).bRanged &&
                !Shooter.Resolve(UntilArrow, &Center, DistanceSq).Character &&
                !Shooter.Resolve(UntilArrow - .001, &Center, DistanceSq - 1.).Character);
            if (!TestTrue(TEXT("箭伤后近战命中"), StrikeNear(20))) return false;
            Moves.Clear();
            Distant->SetActorLocation(Position + FVector(2000,0,0));
            Run(1);
            if (!TestTrue(TEXT("近战退场仍按原箭伤时限参战"), Distant->Participants.Num() == 1 &&
                !Distant->Participants[0].bMelee && Distant->Participants[0].RangedUntil == UntilArrow &&
                Distant->Targets.Num() == 1)) return false;
            Distant->Participants[0].RangedUntil = World->GetTimeSeconds();
            Run(1);
            TestTrue(TEXT("已退场的近战资格不随箭伤到期恢复"), Distant->Participants.IsEmpty());
            if (!TestTrue(TEXT("近战后切弓"), StrikeNear(21))) return false;
            Moves.Clear();
            Ranged(10);
            if (!TestEqual(TEXT("两种命中只登记一次"), Distant->Participants.Num(), 1)) return false;
            Distant->Participants[0].RangedUntil = World->GetTimeSeconds();
            Run(1);
            TestTrue(TEXT("箭伤到期仍保留持续在场的近战贡献"), Distant->Participants.Num() == 1 &&
                Distant->Participants[0].bMelee && Distant->Targets.Num() == 1);
            Distant->SetActorLocation(Position + FVector(5500,0,0));
            Ranged(10);
            TestTrue(TEXT("远离现场后在途箭击杀无奖励特权"), Defeats == 1 && !Awards &&
                Distant->Phase() == Phase::Down && Distant->Participants.IsEmpty());
        }
        auto* Tuning = World->GetSubsystem<UGHDebugTuning>();
        if (!TestNotNull(TEXT("当前世界的训练参数"), Tuning)) return false;
        if (!UGHTrainingRules::PracticeEnabled())
        {
            const int32 Before = Frame.Serial;
            TestTrue(TEXT("未开练习时拒绝新动作"), !Moves.StartTraining(M::Guard, *Beast) &&
                !Moves.StartTraining(M::MultiHit, *Beast) && Frame.Serial == Before);
            const double Armor = Tuning->Baseline(EGHParam::ArmorDefense);
            ON_SCOPE_EXIT { Tuning->SetBaseline(EGHParam::ArmorDefense, Armor); };
            Tuning->SetBaseline(EGHParam::ArmorDefense, 0);
            TestFalse(TEXT("普通反击不读取练习防御"), Beast->CounterInput().Practice.IsSet());
            Walker->Hands().SetWorn(1u << 1, false);
            const int32 Energy = Walker->Stamina();
            Walker->ReceiveCounterattack(*Beast, Beast->CounterInput());
            TestTrue(TEXT("未开练习时忽略调参且不发布练习反馈"), Walker->Health() == 90 &&
                Walker->Stamina() == Energy && !Moves.LastCounter().Volley);
            return true;
        }

        // 以下练习固定在同一世界时刻。每组重置资源和朝向，只调整服务器动作起点。
        {
            const double Armor = Tuning->Baseline(EGHParam::ArmorDefense);
            ON_SCOPE_EXIT { Tuning->SetBaseline(EGHParam::ArmorDefense, Armor); };
            Tuning->SetBaseline(EGHParam::ArmorDefense, 0);
            const auto Input = Beast->CounterInput();
            TestTrue(TEXT("练习护甲设为零仍属于练习反击"), Input.Practice && Input.Practice->ArmorDefense == 0 &&
                Input.Volley == Beast->Counterattacks());
        }
        using Outcome = EGHDefenseOutcome;
        FGHGuardRules Guard;
        TestTrue(TEXT("局部切面含正面边界，排除背面和退化投影"),
            Guard.Covers({1,0,0}, {8,1,0}, {-3,1,FMath::Sqrt(3.)}) &&
            !Guard.Covers({1,0,0}, {8,1,0}, {0,1,1.74}) &&
            !Guard.Covers({1,0,0}, {0,1,0}, {0,-1,0}) &&
            !Guard.Covers({1,0,0}, {1,0,0}, {0,1,0}) &&
            !Guard.Covers({1,0,0}, {0,1,0}, {1,0,0}));
        Guard.ParryMs = Guard.DurationMs + 1;
        FGHMultiHitRules Invalid;
        Invalid.Second.X = Invalid.First.Y - 1;
        TestTrue(TEXT("拒绝越界招架窗与重叠攻击段"), !Guard.Valid() && !Invalid.Valid());
        Walker->Hands().SetWorn(1u << 1, false);
        const auto ResetPlayer = [&](int32 Energy = 10)
        {
            Moves.Clear();
            Moves.Poise = INDEX_NONE;
            Walker->GetWorldTimerManager().ClearTimer(Walker->RecoveryTimer);
            System->SetNumericAttributeBase(UGHVitals::GetHealthAttribute(), 100);
            System->SetNumericAttributeBase(UGHVitals::GetStaminaAttribute(), Energy);
            Walker->SetActorLocationAndRotation(Position, FRotator::ZeroRotator, false, nullptr, ETeleportType::TeleportPhysics);
            Walker->GetCharacterMovement()->SetMovementMode(MOVE_Walking);
        };
        const auto Counter = [&]
        {
            Beast->Warned.Add({FGHActorAuthority(*Walker), true});
            const int32 Volley = Beast->Counterattacks() + 1;
            Beast->Retaliate();
            Beast->Retaliate();
            TestTrue(TEXT("同一预警只结算一次"), Moves.LastCounter().Volley == Volley && Beast->Counterattacks() == Volley);
        };
        ResetPlayer();
        {
            const int32 Before = Frame.Serial;
            const double Cost = Tuning->Baseline(EGHParam::GuardCost);
            ON_SCOPE_EXIT { Tuning->SetBaseline(EGHParam::GuardCost, Cost); };
            Tuning->SetBaseline(EGHParam::GuardCost, -1);
            TestTrue(TEXT("非法配置不占动作"), !Moves.StartTraining(M::Guard, *Beast) && Frame.Serial == Before);
            Counter();
            TestTrue(TEXT("非法格挡配置不能免掉普通反击"), Walker->Health() == 90 && Walker->Stamina() == 10);
        }
        ResetPlayer();
        {
            const double Cost = Tuning->Baseline(EGHParam::GuardCost);
            ON_SCOPE_EXIT { Tuning->SetBaseline(EGHParam::GuardCost, Cost); };
            Tuning->SetBaseline(EGHParam::GuardCost, 3);
            TestTrue(TEXT("按调整后的成本起手"), Moves.StartTraining(M::Guard, *Beast));
        }
        Frame.StartedMs = Time - 100;
        Counter();
        TestTrue(TEXT("举盾期间修改成本不影响本次格挡"), Walker->Stamina() == 7 && Walker->Health() == 95);
        struct FGuardCase { int32 Age, Energy; Outcome Result; int32 Health, Left; bool bBack = false; };
        for (const auto& Sample : TArray<FGuardCase>{
            {0,10,Outcome::Parried,100,10}, {99,10,Outcome::Parried,100,10},
            {100,10,Outcome::Blocked,95,0}, {599,10,Outcome::Blocked,95,0}, {600,10,Outcome::Hit,90,10},
            {100,9,Outcome::GuardBroken,90,0}, {99,10,Outcome::Hit,90,10,true}})
        {
            ResetPlayer(Sample.Energy);
            if (Sample.bBack) Walker->SetActorRotation(FRotator(0.,180.,0.));
            if (!TestTrue(TEXT("服务端批准举盾"), Moves.StartTraining(M::Guard, *Beast))) return false;
            const int32 Serial = Frame.Serial;
            Frame.StartedMs = Time - Sample.Age;
            Counter();
            const auto& Report = Moves.LastCounter();
            const bool bBroken = Sample.Health == 90;
            TestTrue(FString::Printf(TEXT("防御 %d ms 体力=%d 背面=%d"), Sample.Age, Sample.Energy, Sample.bBack),
                Report.Serial == Serial && Report.Outcome == Sample.Result && Report.Applied == 100 - Sample.Health &&
                !Report.bDowned && Report.bStaggered == bBroken && Moves.Poise == (bBroken ? 0 : 6) &&
                Walker->Health() == Sample.Health && Walker->Stamina() == Sample.Left &&
                Walker->GetWorldTimerManager().IsTimerActive(Walker->RecoveryTimer) == (Sample.Left < Sample.Energy) &&
                (!bBroken || Moves.Current() == M::Idle));
        }
        ResetPlayer();
        TestTrue(TEXT("可提前取消举盾"), Moves.StartTraining(M::Guard, *Beast) && Moves.Allows(M::Roll));
        Moves.InterruptForEvade();
        Counter();
        TestTrue(TEXT("取消后不招架也不扣体力"), Moves.LastCounter().Outcome == Outcome::Hit &&
            Walker->Health() == 90 && Walker->Stamina() == 10);
        Counter();
        TestFalse(TEXT("已失衡不重复触发"), Moves.LastCounter().bStaggered);
        ResetPlayer(9);
        GH::Combat::GrantRiposte(*Walker, FGHGuardRules{});
        TestTrue(TEXT("破防倒地前举盾"), Walker->RiposteReady() && Moves.StartTraining(M::Guard, *Beast));
        Frame.StartedMs = Time - 100;
        System->SetNumericAttributeBase(UGHVitals::GetHealthAttribute(), 1);
        const int32 Life = Moves.Life();
        if (GH::Debug::Enabled())
        {
            Walker->SetDebugSprint(825.f);
            TestEqual(TEXT("本次生命使用指定快跑速度"),Walker->DebugSprint(),825.f);
        }
        Counter();
        TestTrue(TEXT("破防致命优先倒地，清除反击且实际只扣一血"), !Walker->RiposteReady() && Moves.LastCounter().bDowned &&
            !Moves.LastCounter().bStaggered && Moves.LastCounter().Applied == 1 && Walker->Stamina() == 0 &&
            Moves.Current() == M::Idle && !Moves.StartTraining(M::Guard, *Beast));
        Beast->Warned.Add({FGHActorAuthority(*Walker), true});
        Walker->ReturnToLanding();
        Walker->ReturnToLanding();
        Beast->Retaliate();
        TestTrue(TEXT("重生只换代一次，旧预警不生效"), Moves.Life() == Life + 1 && !Moves.LastCounter().Volley &&
            Moves.Poise == INDEX_NONE && Walker->Health() == 100 && Walker->DebugSprint() == 0.f);

        ResetPlayer();
        auto* Other = World->SpawnActor<AGHCombatTargetProbe>(Position + FVector(450,200,0), FRotator::ZeroRotator);
        ON_SCOPE_EXIT { if (IsValid(Other)) Other->Destroy(); };
        if (!TestNotNull(TEXT("第二个独立目标夹具"), Other)) return false;
        const auto StartSwing = [&]
        {
            Moves.Clear();
            Beast->HitPoints = 120;
            Beast->Participants.Reset();
            return Moves.StartTraining(M::MultiHit, *Beast);
        };
        const auto SwingTo = [&](int64 Age)
        {
            Frame.StartedMs = Time - Age;
            Moves.AdvanceSwing();
        };
        if (GH::Debug::Enabled())
        {
            // 在服务器同一时刻移动动作时钟，确保改参点严格位于两次结算之间。
            auto* Store = World->GetSubsystem<UGHDebugTuning>();
            if (!TestNotNull(TEXT("调参世界"), Store)) return false;
            const auto Set = [&](EGHParam Id, double Value, bool bReset=false)
            {
                FGHDebugBatch Batch;
                Batch.Base = Store->Revision(Id);
                Batch.Changes.Emplace(Id,Value,bReset);
                return Store->Apply(Batch,false).Ok();
            };
            Beast->Participants.Reset();
            Beast->Participants.Add({FGHActorAuthority(*Walker), true});
            Beast->SensePlayers();
            Beast->StartWarning();
            TestTrue(TEXT("预警中修改护甲"),Set(EGHParam::ArmorDefense,5));
            Beast->Retaliate();
            TestEqual(TEXT("本轮沿用原防御2"),Walker->Health(),90);
            ResetPlayer();
            Beast->StartWarning();
            Beast->Retaliate();
            TestEqual(TEXT("下一轮采用新防御5"),Walker->Health(),93);
            TestTrue(TEXT("恢复护甲基线"),Set(EGHParam::ArmorDefense,0,true));
            ResetPlayer();
            TestTrue(TEXT("原版起手"),StartSwing());
            SwingTo(101);
            TestEqual(TEXT("第一段扣20"),Beast->Health(),100);
            TestTrue(TEXT("两段之间改至25"),Set(EGHParam::Power,25));
            SwingTo(301);
            TestEqual(TEXT("第二段仍扣20"),Beast->Health(),80);
            TestTrue(TEXT("热改后起手"),StartSwing());
            SwingTo(101);
            TestEqual(TEXT("新第一段扣25"),Beast->Health(),95);
            SwingTo(301);
            TestEqual(TEXT("新第二段扣25"),Beast->Health(),70);
            TestTrue(TEXT("恢复双段基线"),Set(EGHParam::Power,0,true));
            Moves.Clear();
            TestFalse(TEXT("拒绝翻滚与疾步优先级相同"),Set(EGHParam::DashPriority,40));
            TestEqual(TEXT("拒绝后保留原优先级"), Store->Get(EGHParam::DashPriority), 30.);
            TestTrue(TEXT("热改前按下"),Moves.Press(42,Beast));
            Frame.PressedMs = Time - 220;
            TestTrue(TEXT("按压中改至250毫秒"),Set(EGHParam::LightMs,250));
            TestTrue(TEXT("本次按压按200毫秒进入蓄力"),Moves.Current() == M::Charge && Moves.ChargeTiming().LightMs == 200);
            TestTrue(TEXT("清除按压后再次按下"),Moves.CancelPress(42) && Moves.Press(43,Beast));
            Frame.PressedMs = Time - 249;
            TestTrue(TEXT("下一次按压第249毫秒仍为轻点"),Moves.Current() != M::Charge);
            --Frame.PressedMs;
            TestTrue(TEXT("第250毫秒开始蓄力"),Moves.Current() == M::Charge);
            TestTrue(TEXT("恢复轻蓄起点"),Moves.CancelPress(43) && Set(EGHParam::LightMs,0,true));
            ResetMelee();
            TestTrue(TEXT("关闭缓存前已按下"), Tap(44) && PressFor(45,0) && Set(EGHParam::BufferMs,0));
            TestTrue(TEXT("原按压仍可缓存"), Release(45) && Frame.QueuedId == 45 && Moves.CancelPress(45));
            TestTrue(TEXT("关闭缓存后过早轻点不排队"), PressFor(46,0) && !Release(46) &&
                !Frame.QueuedId && !Frame.PressId && Beast->Health() == 100);
            TestTrue(TEXT("恢复缓存时长"),Set(EGHParam::BufferMs,0,true));

            // 按下、预输入和实际出手各保留自己的窗口、距离与领域版本。
            using P = EGHParam;
            ResetMelee();
            Walker->SetActorRotation((Beast->GetActorLocation() - Walker->GetActorLocation()).Rotation());
            const int32 Original = Store->Revision(P::TapContactBeginMs);
            TestTrue(TEXT("非法窗口与剑偏移不改值或版本"),
                !Set(P::TapContactEndMs,90) && !Set(P::SwordOffsetMs,150) &&
                Store->Revision(P::TapContactBeginMs) == Original && Store->Get(P::TapContactEndMs) == 145.);
            if (!TestTrue(TEXT("热改前先按下"), PressFor(47,0))) return false;
            TestTrue(TEXT("按住时缩短手长和推迟接触"), Set(P::FistReachCm,30) && Set(P::TapContactBeginMs,120));
            TestTrue(TEXT("首次出手沿用旧快照"), Release(47) && Frame.BeginMs == 90 && Beast->Health() == 100);
            Frame.StartedMs = Time - 110;
            if (!TestTrue(TEXT("下一轻点进入缓存"), Tap(48) && Frame.QueuedId == 48)) return false;
            const int32 QueuedVersion = Store->Revision(P::FistReachCm);
            TestTrue(TEXT("恢复参数不覆盖已缓存攻击"),
                Set(P::FistReachCm,0,true) && Set(P::TapContactBeginMs,0,true));
            AdvanceQueueBy(190);
            Moves.TickMelee();
            TestTrue(TEXT("实际执行仍用短距离和新窗口"), Frame.OriginPress == 48 && Frame.BeginMs == 120 &&
                Moves.Active.Shape.Revision == QueuedVersion && Moves.Active.Shape.ReachCm == 30.);
            Contact();
            TestTrue(TEXT("距离不足不能扣血"), Beast->Health() == 100 && !Moves.Active.Instance);
            Frame.StartedMs = Time - 600;
            if (!TestTrue(TEXT("恢复后新按压使用基线"), PressFor(49,0) && Moves.Release(49,PressGeneration,Beast) &&
                Frame.BeginMs == 90 && Moves.Active.Shape.ReachCm == 125.)) return false;
            TestTrue(TEXT("前摇期间改参"), Set(P::FistReachCm,30) && Set(P::TapContactBeginMs,120));
            Moves.AdvanceMelee(Frame.StartedMs + 91);
            TestTrue(TEXT("旧实例仍在第一个有效毫秒命中"), Beast->Health() == 80 && !Moves.Active.Instance);
            TestTrue(TEXT("恢复近战判定基线"), Set(P::FistReachCm,0,true) && Set(P::TapContactBeginMs,0,true));
        }
        if (!TestTrue(TEXT("批准双段动作"), StartSwing())) return false;
        Moves.Swing.Targets.Add(UGHActions::FSwingTarget{Other, Other->Encounter()});
        SwingTo(100);
        TestTrue(TEXT("启动和第一段左边界之前没有即时普攻"), Beast->Health() == 120 &&
            Beast->Participants.IsEmpty() && !Moves.Press(40, Beast));
        Frame.StartedMs = Time - 101;
        const int32 AttackSerial = Frame.Serial;
        TestTrue(TEXT("拒绝举盾不会推进上一招"), !Moves.StartTraining(M::Guard, *Beast) &&
            Frame.Serial == AttackSerial && Moves.Swing.ProgressMs == 100 && Beast->Health() == 120 &&
            Beast->Participants.IsEmpty());
        SwingTo(101);
        if (!TestTrue(TEXT("同段两个独立目标"), Beast->Health() == 100 && Other->Health() == 100 &&
            Moves.Swing.Targets.Num() == 2)) return false;
        TestFalse(TEXT("同段第二个碰撞体不得再结算"), Moves.TrySegment(Moves.Swing.Targets[0], 0));
        SwingTo(150);
        SwingTo(240);
        TestTrue(TEXT("同段多帧与空档只命中一次"), Beast->Health() == 100 && Other->Health() == 100);
        Frame.StartedMs = Time - 301;
        TestTrue(TEXT("尾帧未处理前不能换装、骑乘或覆盖动作"), !Moves.Allows(M::Equip) &&
            !Moves.Allows(M::Mount) && !Moves.Press(41, Beast) && Beast->Health() == 100);
        SwingTo(301);
        TestTrue(TEXT("尾帧后正常换装和骑乘"), Moves.Allows(M::Equip) && Moves.Allows(M::Mount));
        SwingTo(400);
        TestTrue(TEXT("尾帧完成第二段后释放集合"), Beast->Health() == 80 && Other->Health() == 80 &&
            !Moves.Swing.Serial && Moves.Swing.Targets.IsEmpty() && !Moves.IsComponentTickEnabled());

        TestTrue(TEXT("重启一招"), StartSwing());
        SwingTo(500);
        TestTrue(TEXT("单个长帧跨过两段"), Beast->Health() == 80 && Beast->Participants.Num() == 1);
        {
            const double Power = Tuning->Baseline(EGHParam::Power);
            ON_SCOPE_EXIT { Tuning->SetBaseline(EGHParam::Power, Power); };
            Tuning->SetBaseline(EGHParam::Power, 25);
            TestTrue(TEXT("调整双段威力后起手"), StartSwing());
        }
        SwingTo(300);
        TestTrue(TEXT("双段期间修改威力不影响当前招式"), Beast->Health() == 70);
        TestTrue(TEXT("中断前起手"), StartSwing());
        Frame.StartedMs = Time - 179;
        TestFalse(TEXT("179 毫秒禁止翻滚"), Moves.Allows(M::Roll));
        --Frame.StartedMs;
        TestTrue(TEXT("180 毫秒允许翻滚"), Moves.Allows(M::Roll));
        Moves.InterruptForEvade();
        SwingTo(300);
        TestTrue(TEXT("切换前的第一段生效，之后不再补伤害"), Beast->Health() == 100 && !Moves.Swing.Serial);

        TestTrue(TEXT("先启动后放置遮挡"), StartSwing());
        Wall = AddBox(Midpoint, FVector(10,100,150));
        SwingTo(120);
        TestTrue(TEXT("遮挡不扣血也不占命中键"), Beast->Health() == 120 && Beast->Participants.IsEmpty());
        Wall->DestroyComponent();
        SwingTo(140);
        TestTrue(TEXT("本段内恢复可达后首次命中"), Beast->Health() == 100);
        const FGHArrowSource InFlight(*Walker);
        TestTrue(TEXT("原控制期射手有效"), InFlight.Get() == Walker);
        auto LateHit = FGHImpactEvent::Contact(*Walker, *Beast, EGHImpactSource::Arrow,
            Beast->GetActorLocation(), FVector::ForwardVector);
        Rebind();
        TestTrue(TEXT("同人重控后旧弹道和命中均失效"), !InFlight.Get() && !Beast->Strike(*Walker, 1, LateHit));
        SwingTo(300);
        TestTrue(TEXT("重新控制不恢复旧攻击"), Beast->Health() == 100 && !Moves.Swing.Serial);

        TestTrue(TEXT("攻击者倒地前启动"), StartSwing());
        SwingTo(160);
        System->SetNumericAttributeBase(UGHVitals::GetHealthAttribute(), 1);
        Counter();
        auto* Incoming = World->SpawnActor<APlayerController>();
        if (!TestNotNull(TEXT("倒地接管者"), Incoming)) return false;
        auto* IncomingSession = NewObject<UGHPlayerSession>(Incoming);
        IncomingSession->RegisterComponent();
        FGHSessionSnapshot Book;
        Book.Journal.Skills.RecordLearning(DefaultDash);
        IncomingSession->RestorePlayer(MoveTemp(Book));
        const auto DownLife = Moves.Life();
        Incoming->Possess(Walker);
        TestTrue(TEXT("倒地换人恢复已学能力，不能提前使用或学习"),
            !Walker->Health() && Moves.Life() == DownLife && Walker->KnowsDash(DefaultDash) &&
            !CastDash(DefaultDash) && !Walker->GrantSkill(3002));
        Walker->ReturnToLanding();
        TestTrue(TEXT("原地复活保留新控制者的技能和账本"), Moves.Life() == DownLife + 1 && Walker->Health() &&
            Walker->KnowsDash(DefaultDash) && IncomingSession->State().Skills.Learned.Num() == 1);
        Player->Possess(Walker);
        Incoming->Destroy();
        SwingTo(300);
        TestTrue(TEXT("攻击者倒地和原地重生不补第二段"), Beast->Health() == 100 && !Moves.Swing.Serial);

        ResetPlayer();
        TestTrue(TEXT("目标刷新前启动"), StartSwing());
        const int32 Encounter = Beast->Encounter();
        Beast->HitPoints = 1;
        SwingTo(160);
        TestTrue(TEXT("第一段击败立即打断状态树"), Beast->Health() == 0 && Beast->Phase() == Phase::Down);
        Advance(82);
        SwingTo(300);
        TestTrue(TEXT("目标换代拒绝旧攻击第二段"), Beast->Encounter() == Encounter + 1 &&
            Beast->Health() == 120 && Beast->Participants.IsEmpty());

        for (const M Evade : {M::Dash, M::Roll, M::Slide})
        {
            ResetPlayer(100);
            // 普攻与双段练习分别经过 AdvanceMelee 和 AdvanceSwing，均在闪避时补算第一击。
            const bool bStarted = Evade == M::Roll ? PressFor(51, 0) && Moves.Release(51, PressGeneration, Beast) : StartSwing();
            if (!TestTrue(TEXT("闪避前攻击起手"), bStarted)) return false;
            Beast->HitPoints = 1;
            Frame.StartedMs = Time - 250;
            if (!TestTrue(TEXT("已进入闪避窗口"), Moves.Allows(Evade))) return false;
            const FGHActionEpoch Before(*Walker);
            const auto& Roots = Movement->CurrentRootMotion.PendingAddRootMotionSources;
            const int32 RootCount = Roots.Num();
            const auto Hook = AGHTrainingBeast::Defeated.AddLambda([&](AGHTrainingBeast& Target,
                const TArray<FGHActorAuthority>& Members)
            {
                if (&Target != Beast) return;
                TestTrue(TEXT("击败资格属于出手时的控制者"), Members.Num() == 1 && Members[0].Current() == Walker);
                Rebind();
                TestTrue(TEXT("同人同命重控不能恢复原击败资格"), Members.Num() == 1 && !Members[0].Current());
            });
            if (Evade == M::Dash)
                TestFalse(TEXT("结算中换控拒绝疾步"), CastDash(DefaultDash));
            else
            {
                Movement->bRoll = Evade == M::Roll;
                Movement->bSprinting = Movement->bWantsToCrouch = Evade == M::Slide;
                Movement->Velocity = FVector::ForwardVector * (Movement->Rules().MoveSlideGate + 10.f);
                Movement->PerformMovement(.016f);
            }
            AGHTrainingBeast::Defeated.Remove(Hook);
            if (!TestTrue(TEXT("补算击败时同命重控，原闪避不扣费、不位移、不进入冷却"),
                !Beast->Health() && !Before.Matches(*Walker) && Before.Life == Moves.Life() &&
                Frame.Motion == M::Idle && Walker->Stamina() == 100 && !Walker->DashCooldownMs(DefaultDash) &&
                Roots.Num() == RootCount && Step.Action == EGHTraversal::None && !Step.Cooldown)) return false;
            Advance(82);
        }
        for (const auto Type : {EGHTraversal::Roll, EGHTraversal::Slide})
        {
            Step.Start(Type, Movement->Rules());
            Step.Cooldown = .65f;
            Player->UnPossess();
            Walker->Traversal.Started -= .2;
            Player->Possess(Walker);
            TestTrue(TEXT("同人重绑只恢复剩余的共享闪避冷却"),
                Step.Action == EGHTraversal::None && FMath::IsNearlyEqual(Step.Cooldown, .45f));
        }
        Moves.Clear();
        Frame.Serial = MAX_int32;
        TestTrue(TEXT("权威序号耗尽不能复用"), !Moves.StartTraining(M::MultiHit, *Beast) &&
            Frame.Serial == MAX_int32 && !Moves.Swing.Serial);
        auto* Replacement = World->SpawnActor<APlayerController>();
        if (!TestNotNull(TEXT("接管同一角色的控制器"), Replacement)) return false;
        const AGHTrainingBeast::FParticipant Original{FGHActorAuthority(*Walker), true};
        Player->UnPossess();
        Replacement->Possess(Walker);
        TestTrue(TEXT("无会话的控制器不能继承技能和冷却"), !Walker->HasSkill(DefaultDash) &&
            !Walker->DashCooldownMs(DefaultDash) && !Walker->RollCooldown());
        TestTrue(TEXT("新控制器不继承原玩家的命中贡献和预警"),
            Walker->GetController() == Replacement && !Original.Resolve(World->GetTimeSeconds()).Character &&
            !(Original == AGHTrainingBeast::FParticipant{FGHActorAuthority(*Walker), true}));
        Replacement->UnPossess();
        Replacement->Destroy();
        Player->Possess(Walker);
        TestTrue(TEXT("原玩家重新接管也不恢复旧贡献"), !Original.Resolve(World->GetTimeSeconds()).Character &&
            AGHTrainingBeast::FParticipant{FGHActorAuthority(*Walker), true}.Resolve(World->GetTimeSeconds()).Character == Walker);

        const int32 LastEncounter = Beast->Encounter();
        {
            FStateTreeExecutionContext Context(*Beast, *Beast->Brain->Tree, Beast->Brain->Data);
            Context.Stop();
        }
        AddExpectedErrorPlain(TEXT("训练兽状态树意外终止"));
        Beast->Tick(0.f);
        TestTrue(TEXT("状态树终止释放目标，再次召唤不复用旧遭遇号"),
            !IsValid(Beast) && !Camp->Beast && Camp->SummonBeast(*Walker, GH::Monsters::DefaultMonster) == EGHResult::Success &&
            Camp->Beast->Encounter() == LastEncounter + 1 && Camp->Beast->IsActorTickEnabled());
        return true;
    });
}
#endif
