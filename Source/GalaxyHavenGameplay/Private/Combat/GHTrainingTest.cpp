#include "Combat/GHTrainingBeast.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Abilities/GHAbilities.h"
#include "AbilitySystemComponent.h"
#include "Components/BoxComponent.h"
#include "Debug/GHDebug.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "TimerManager.h"
#include "Planet/GHHomeScene.h"
#include "Planet/GHPlanetCharacter.h"
#include "Planet/GHPlanetMovement.h"
#include <gametools/combat/strike.hpp>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHTrainingTest, "GalaxyHaven.Server.TrainingFight",
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHTrainingTest::RunTest(const FString&)
{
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

    // 普攻三段、重击两端和穿卸护甲。旧算法只作为单击兼容基准。
    for (const int32 Power : {20, 25, 35, 30, 60, 12})
    {
        for (const int32 Armor : {0, 2})
        {
            if (Armor && Power != 12) continue;
            for (const int32 Hp : {120, Power - Armor, 1, 0})
            {
                using namespace gametools::combat;
                const auto Old = resolve_hit(Power, Armor, false, 15000, 0, Hp);
                const DamagePart Parts[]{{Power, Armor}};
                const auto Hit = resolve_strike({Parts}, {Hp});
                TestTrue(FString::Printf(TEXT("单击对照 威力=%d 护甲=%d 生命=%d"), Power, Armor, Hp),
                    Hit.status == Old.status && Hit.damage == Old.damage && Hit.applied == Old.applied &&
                    Hit.after.hp == Old.hp_after && Hit.downed_now == Old.downed_now && !Hit.absorbed);
            }
        }
    }

    // 在共享星球的外侧搭一个临时平面，独立验证真正的属性集、能力和服务端命中校验。
    const FVector Position = GH::Planet::HomeCenter + FVector(0,0,30000);
    auto* Player = World->SpawnActor<APlayerController>();
    auto* Walker = World->SpawnActor<AGHPlanetCharacter>(Position, FRotator::ZeroRotator);
    AGHTrainingBeast* Beast = nullptr;
    AActor* Stage = World->SpawnActor<AActor>();
    ON_SCOPE_EXIT
    {
        if (IsValid(Beast)) Beast->Destroy();
        if (IsValid(Walker)) Walker->Destroy();
        if (IsValid(Player)) Player->Destroy();
        if (IsValid(Stage)) Stage->Destroy();
    };
    if (!TestTrue(TEXT("创建临时测试角色"), Player && Walker && Stage)) return false;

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
        Walker->Stamina() == 100 && !Walker->KnowsDash())) return false;
    Beast = AGHTrainingBeast::SpawnNear(*Walker);
    if (!TestNotNull(TEXT("训练兽选择可见地表"), Beast)) return false;
    if (!TestTrue(TEXT("专用服启动状态树"), Beast->Brain && Beast->IsActorTickEnabled())) return false;
    // 固定世界时钟，仅平移测试帧的起点，覆盖帧率无法稳定命中的毫秒边界。
    using GH::Melee::EStage;
    using M = EGHMotion;
    auto& Moves = Walker->Actions();
    const int64 Time = Moves.Now();
    auto& Frame = Moves.Authoritative;
    struct FSample { int64 Age; EStage Tier; int32 Damage; };
    for (const auto& [Age, Tier, Damage] : TArray<FSample>{
        {0,EStage::Tap,20}, {199,EStage::Tap,20}, {200,EStage::Light,35}, {599,EStage::Light,44},
        {600,EStage::Heavy,45}, {800,EStage::Heavy,50}, {1199,EStage::Heavy,59},
        {1200,EStage::Full,60}, {3499,EStage::Full,60}, {3500,EStage::Expired,0}})
    {
        Moves.Clear();
        TestTrue(TEXT("按下成功"), Moves.Press(8, *Beast));
        Frame.PressedMs = Time - Age;
        const bool bCharged = Moves.Current() == M::Charge;
        TestTrue(FString::Printf(TEXT("档位与威力 %lld"), Age), GH::Melee::Stage(Age) == Tier &&
            (Tier == EStage::Expired ? Moves.HeldMs() == -1 && !Moves.Release(8,1,*Beast) :
            bCharged == (Tier != EStage::Tap) && Moves.Power(bCharged) == Damage));
        TestTrue(TEXT("按住或超时不扣血"), Beast->Health() == 120);
    }
    Moves.Clear();
    Moves.Commit(M::Strike);
    Frame.StartedMs = Time - 179;
    TestFalse(TEXT("普攻打断前一毫秒"), Moves.Allows(M::Roll));
    --Frame.StartedMs;
    TestTrue(TEXT("普攻打断起点"), Moves.Allows(M::Roll));
    Frame.StartedMs = Time - 579;
    TestEqual(TEXT("连段末端"), Moves.Power(false), 25);
    --Frame.StartedMs;
    TestEqual(TEXT("连段截止"), Moves.Power(false), 20);
    Moves.Commit(M::Heavy);
    Frame.StartedMs = Time - 359;
    TestFalse(TEXT("重击打断前一毫秒"), Moves.Allows(M::Roll));
    --Frame.StartedMs;
    TestTrue(TEXT("重击打断起点"), Moves.Allows(M::Roll));
    Moves.Clear();
    Moves.Commit(M::Strike);
    Frame.StartedMs = Time - 400;
    TestTrue(TEXT("收招中按住"), Moves.Press(9, *Beast));
    Frame.PressedMs = Time - 300;
    TestTrue(TEXT("提前松开长按不补普攻"), !Moves.Release(9,1,*Beast) &&
        !Frame.PressId && Moves.Combo() == 1 && Beast->Health() == 120);
    TestTrue(TEXT("再按下"), Moves.Press(10,*Beast));
    Frame.StartedMs = Time - 900;
    Frame.PressedMs = Time - 800;
    TestTrue(TEXT("收招后计入最初按住时间"), Moves.Power(true) == 50 && Moves.Current() == M::Charge);
    TestTrue(TEXT("拒绝旧取消和重复按下"), !Moves.CancelPress(9) && !Moves.Press(11,*Beast) && Moves.HeldMs() == 800);
    TestTrue(TEXT("取消后松键不出招"), Moves.CancelPress(10) && !Moves.Release(10,1,*Beast) && Beast->Health() == 120);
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
    TestTrue(TEXT("松开时遮挡也要清掉按压"), Moves.Press(12,*Beast) && !Moves.Release(12,1,*Beast) && !Frame.PressId);
    TestTrue(TEXT("墙体遮挡不扣血也不占攻击间隔"), !Walker->TryAttack(Beast) && Beast->Health() == 120);
    Wall->DestroyComponent();
    Advance(30);
    TestTrue(TEXT("围观触发警戒，不触发伤害和参战资格"), Beast->Phase() == Phase::Alert &&
        Beast->Focus.Get() == Walker && Beast->Participants.IsEmpty() && Beast->Counterattacks() == 0);
    TestTrue(TEXT("越界或伪造重击不占用动作"), !Walker->TryAttack(Beast, 19) && !Walker->TryAttack(Beast, 61) &&
        !Walker->TryAttack(Beast, 60) && Walker->Actions().Current() == EGHMotion::Idle && Beast->Health() == 120);
    TestTrue(TEXT("一次命中，重复请求不得再次扣血"), Walker->TryAttack(Beast) && !Walker->TryAttack(Beast) &&
        Beast->Health() == 100 && Beast->Encounter() == 1);
    TestTrue(TEXT("受击后进入预警"), Until(Phase::Windup));
    Advance(7);
    TestTrue(TEXT("预警阶段不提前结算"), Beast->Phase() == Phase::Windup && Walker->Health() == 100);
    TestTrue(TEXT("未学拒绝，学习只授予一次"), !Walker->TryDash() && Walker->LearnDash() &&
        !Walker->LearnDash() && Walker->KnowsDash());
    Player->UnPossess();
    Player->Possess(Walker);
    Walker->GetCharacterMovement()->SetMovementMode(MOVE_Walking);
    TestTrue(TEXT("重绑不丢能力或重复扣费"), Walker->KnowsDash() && Walker->TryDash() &&
        Walker->Stamina() == 75 && Walker->DashCooldownMs() > 0 && !Walker->TryDash() && Walker->Stamina() == 75);
    TestTrue(TEXT("疾步期间免伤但计入一次出招"), Until(Phase::Strike) && Beast->Counterattacks() == 1 &&
        Walker->Health() == 100);
    Walker->Actions().Clear();
    auto* System = Walker->GetAbilitySystemComponent();
    FGameplayEffectQuery Cooldown;
    Cooldown.EffectDefinition = UGHDashCooldown::StaticClass();
    System->RemoveActiveEffects(Cooldown);
    System->SetNumericAttributeBase(UGHVitals::GetStaminaAttribute(), 24);
    TestTrue(TEXT("差一个体力时既不扣费也不触发冷却"), !Walker->TryDash() && Walker->Stamina() == 24 &&
        Walker->DashCooldownMs() == 0);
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
    TestTrue(TEXT("重新出手后恢复仇恨"), Walker->TryAttack(Beast) && Until(Phase::Windup));
    Walker->Actions().Clear();
    TestTrue(TEXT("准备蓄力"), Walker->Actions().Press(1, *Beast));
    System->SetNumericAttributeBase(UGHVitals::GetHealthAttribute(), 1);
    TestTrue(TEXT("过量反击只倒地一次并清空仇恨和蓄力"), Until(Phase::Strike) && Walker->Health() == 0 &&
        Beast->Participants.IsEmpty() && !Walker->TryAttack(Beast) && Walker->Actions().Current() == EGHMotion::Idle);
    Walker->ReturnToLanding();
    Advance(35);
    TestTrue(TEXT("安全落点恢复生命，不再自动反击"), Walker->Health() == 100 && Walker->KnowsDash() &&
        Beast->Counterattacks() == 5);
    TestTrue(TEXT("第三轮出手后开始预警"), Walker->TryAttack(Beast) && Beast->Health() == 60 &&
        Until(Phase::Windup));
    Walker->Actions().Clear();
    Walker->Actions().Commit(EGHMotion::Charge);
    TestTrue(TEXT("底层起始威力不能伪报满力伤害"),
        !Walker->TryAttack(Beast, 60) && Beast->Health() == 60 && Walker->Actions().Current() == EGHMotion::Charge);
    TestTrue(TEXT("服务端按当前蓄力时间结算重击"), Walker->TryAttack(Beast, 30) && Beast->Health() == 30 &&
        Walker->Actions().Current() == EGHMotion::Heavy);
    Walker->Actions().Clear();
    Walker->Actions().Commit(EGHMotion::Charge);
    TestTrue(TEXT("再次重击击败训练兽"),
        Walker->TryAttack(Beast, 30));
    Walker->Actions().Clear();
    TestTrue(TEXT("致命伤立即抢占预警，倒地期间拒绝命中"), Beast->Phase() == Phase::Down &&
        Beast->Health() == 0 && Beast->Participants.IsEmpty() && !Walker->TryAttack(Beast));
    Advance(79);
    TestTrue(TEXT("倒地未满八秒不反击也不提前刷新"), Beast->Health() == 0 &&
        Beast->Counterattacks() == 5 && Beast->Encounter() == 1);
    Advance(3);
    TestTrue(TEXT("状态树刷新并清空仇恨"), Beast->Encounter() == 2 && Beast->Health() == 120 &&
        Beast->Participants.IsEmpty() && Beast->Phase() == Phase::Alert);
    {
        // 临时目标只测命中后的归属和反击。实际箭矢飞行与委托进度由双端 ArcheryParty 验证。
        auto* Distant = World->SpawnActor<AGHTrainingBeast>(Position + FVector(2000,0,0), FRotator::ZeroRotator);
        if (!TestNotNull(TEXT("远程训练目标"), Distant)) return false;
        int32 Defeats = 0, Awards = 0;
        const auto Handle = AGHTrainingBeast::Defeated.AddLambda([&](AGHTrainingBeast& Target,
            const TArray<AGHPlanetCharacter*>& Members)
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
        const auto Arrow = [&](int32 Damage)
        {
            using namespace gametools::combat;
            const DamagePart Parts[]{{Damage}};
            Distant->HitByArrow(*Walker, resolve_strike({Parts}, {Distant->Health()}));
        };
        const auto Run = [&](int32 Steps)
        {
            for (int32 I = 0; I < Steps; ++I) Distant->Tick(.1f);
        };
        Run(2);
        TestTrue(TEXT("远处围观不触发警戒，不能从远处挥剑"), Distant->Phase() == Phase::Idle &&
            !Distant->CanReach(*Walker));
        Arrow(20);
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
        Distant->Participants[0].ArrowUntil = World->GetTimeSeconds();
        Run(1);
        TestTrue(TEXT("贡献截止时移出参与者"), Distant->Participants.IsEmpty() && Distant->Targets.IsEmpty());
        Arrow(20);
        if (!TestEqual(TEXT("重新命中登记一次"), Distant->Participants.Num(), 1)) return false;
        Distant->Participants[0].ArrowUntil = World->GetTimeSeconds() + .1;
        Arrow(20);
        TestTrue(TEXT("再次命中刷新时限且不重复登记"), Distant->Participants.Num() == 1 &&
            Distant->Participants[0].ArrowUntil > World->GetTimeSeconds() + 1.);
        const double UntilArrow = Distant->Participants[0].ArrowUntil;
        Distant->SetActorLocation(Position + FVector(800,0,0));
        if (!TestTrue(TEXT("箭伤后近战命中"), Walker->TryAttack(Distant))) return false;
        Moves.Clear();
        Distant->SetActorLocation(Position + FVector(2000,0,0));
        Run(1);
        if (!TestTrue(TEXT("近战退场仍按原箭伤时限参战"), Distant->Participants.Num() == 1 &&
            !Distant->Participants[0].bMelee && Distant->Participants[0].ArrowUntil == UntilArrow &&
            Distant->Targets.Num() == 1)) return false;
        Distant->Participants[0].ArrowUntil = World->GetTimeSeconds();
        Run(1);
        TestTrue(TEXT("已退场的近战资格不随箭伤到期恢复"), Distant->Participants.IsEmpty());
        Distant->SetActorLocation(Position + FVector(800,0,0));
        if (!TestTrue(TEXT("近战后切弓"), Walker->TryAttack(Distant))) return false;
        Moves.Clear();
        Arrow(10);
        if (!TestEqual(TEXT("两种命中只登记一次"), Distant->Participants.Num(), 1)) return false;
        Distant->Participants[0].ArrowUntil = World->GetTimeSeconds();
        Run(1);
        TestTrue(TEXT("箭伤到期仍保留持续在场的近战贡献"), Distant->Participants.Num() == 1 &&
            Distant->Participants[0].bMelee && Distant->Targets.Num() == 1);
        Distant->SetActorLocation(Position + FVector(5500,0,0));
        Arrow(10);
        TestTrue(TEXT("远离现场后在途箭击杀无奖励特权"), Defeats == 1 && !Awards &&
            Distant->Phase() == Phase::Down && Distant->Participants.IsEmpty());
    }
    auto& Tuning = *GetMutableDefault<UGHTrainingRules>();
    if (!UGHTrainingRules::PracticeEnabled())
    {
        const int32 Before = Frame.Serial;
        TestTrue(TEXT("未开练习时拒绝新动作"), !Moves.StartTraining(M::Guard, *Beast) &&
            !Moves.StartTraining(M::MultiHit, *Beast) && Frame.Serial == Before);
        TGuardValue<int32> PowerOverride(Tuning.CounterPower, 100);
        TGuardValue<int32> ArmorOverride(Tuning.ArmorDefense, 0);
        Walker->Hands().SetWorn(1u << 1, false);
        const int32 Energy = Walker->Stamina();
        Walker->ReceiveCounterattack(*Beast);
        TestTrue(TEXT("未开练习时忽略调参且不发布练习反馈"), Walker->Health() == 90 &&
            Walker->Stamina() == Energy && !Moves.LastCounter().Volley);
        return true;
    }

    // 以下练习固定在同一世界时刻。每组重置资源和朝向，只调整服务器动作起点。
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
        Beast->Warned.Add(AGHTrainingBeast::FParticipant{Walker, Moves.Life(), true});
        const int32 Volley = Beast->Counterattacks() + 1;
        Beast->Retaliate();
        Beast->Retaliate();
        TestTrue(TEXT("同一预警只结算一次"), Moves.LastCounter().Volley == Volley && Beast->Counterattacks() == Volley);
    };
    ResetPlayer();
    {
        const int32 Before = Frame.Serial;
        TGuardValue<int32> InvalidCost(Tuning.Guard.StaminaCost, -1);
        TestTrue(TEXT("非法配置不占动作"), !Moves.StartTraining(M::Guard, *Beast) && Frame.Serial == Before);
        Counter();
        TestTrue(TEXT("非法格挡配置不能免掉普通反击"), Walker->Health() == 90 && Walker->Stamina() == 10);
    }
    ResetPlayer();
    {
        TGuardValue<int32> Discount(Tuning.Guard.StaminaCost, 3);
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
    TestTrue(TEXT("破防倒地前举盾"), Moves.StartTraining(M::Guard, *Beast));
    Frame.StartedMs = Time - 100;
    System->SetNumericAttributeBase(UGHVitals::GetHealthAttribute(), 1);
    const int32 Life = Moves.Life();
    if (GH::Debug::Enabled())
    {
        Walker->SetDebugSprint(825.f);
        TestEqual(TEXT("本次生命使用指定快跑速度"),Walker->DebugSprint(),825.f);
    }
    Counter();
    TestTrue(TEXT("破防致命优先倒地，实际只扣一血"), Moves.LastCounter().bDowned &&
        !Moves.LastCounter().bStaggered && Moves.LastCounter().Applied == 1 && Walker->Stamina() == 0 &&
        Moves.Current() == M::Idle && !Moves.StartTraining(M::Guard, *Beast));
    Beast->Warned.Add(AGHTrainingBeast::FParticipant{Walker, Life, true});
    Walker->ReturnToLanding();
    Walker->ReturnToLanding();
    Beast->Retaliate();
    TestTrue(TEXT("重生只换代一次，旧预警不生效"), Moves.Life() == Life + 1 && !Moves.LastCounter().Volley &&
        Moves.Poise == INDEX_NONE && Walker->Health() == 100 && Walker->DebugSprint() == 0.f);

    ResetPlayer();
    auto* Other = World->SpawnActor<AGHTrainingBeast>(Position + FVector(450,200,0), FRotator::ZeroRotator);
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
        Beast->Participants.Add(AGHTrainingBeast::FParticipant{Walker, Moves.Life(), true});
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
        TestTrue(TEXT("热改前按下"),Moves.Press(42,*Beast));
        Frame.PressedMs = Time - 220;
        TestTrue(TEXT("按压中改至250毫秒"),Set(EGHParam::LightMs,250));
        TestTrue(TEXT("本次按压按200毫秒进入蓄力"),Moves.Current() == M::Charge && Moves.ChargeTiming().LightMs == 200);
        TestTrue(TEXT("清除按压后再次按下"),Moves.CancelPress(42) && Moves.Press(43,*Beast));
        Frame.PressedMs = Time - 249;
        TestTrue(TEXT("下一次按压第249毫秒仍为轻点"),Moves.Current() != M::Charge);
        --Frame.PressedMs;
        TestTrue(TEXT("第250毫秒开始蓄力"),Moves.Current() == M::Charge);
        TestTrue(TEXT("恢复轻蓄起点"),Moves.CancelPress(43) && Set(EGHParam::LightMs,0,true));
    }
    if (!TestTrue(TEXT("批准双段动作"), StartSwing())) return false;
    Moves.Swing.Targets.Add(UGHActions::FSwingTarget{Other, Other->Encounter()});
    SwingTo(100);
    TestTrue(TEXT("启动和第一段左边界之前没有即时普攻"), Beast->Health() == 120 &&
        Beast->Participants.IsEmpty() && !Moves.Press(40, *Beast));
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
        !Moves.Allows(M::Mount) && !Moves.Press(41, *Beast) && Beast->Health() == 100);
    SwingTo(301);
    TestTrue(TEXT("尾帧后正常换装和骑乘"), Moves.Allows(M::Equip) && Moves.Allows(M::Mount));
    SwingTo(400);
    TestTrue(TEXT("尾帧完成第二段后释放集合"), Beast->Health() == 80 && Other->Health() == 80 &&
        !Moves.Swing.Serial && Moves.Swing.Targets.IsEmpty() && !Moves.IsComponentTickEnabled());

    TestTrue(TEXT("重启一招"), StartSwing());
    SwingTo(500);
    TestTrue(TEXT("单个长帧跨过两段"), Beast->Health() == 80 && Beast->Participants.Num() == 1);
    {
        TGuardValue<int32> ExtraPower(Tuning.MultiHit.Power, 25);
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
    Player->UnPossess();
    Player->Possess(Walker);
    SwingTo(300);
    TestTrue(TEXT("重新控制不恢复旧攻击"), Beast->Health() == 100 && !Moves.Swing.Serial);

    TestTrue(TEXT("攻击者倒地前启动"), StartSwing());
    SwingTo(160);
    System->SetNumericAttributeBase(UGHVitals::GetHealthAttribute(), 1);
    Counter();
    Walker->ReturnToLanding();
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
    Moves.Clear();
    Frame.Serial = MAX_int32;
    TestTrue(TEXT("权威序号耗尽不能复用"), !Moves.StartTraining(M::MultiHit, *Beast) &&
        Frame.Serial == MAX_int32 && !Moves.Swing.Serial);
    return true;
}
#endif
