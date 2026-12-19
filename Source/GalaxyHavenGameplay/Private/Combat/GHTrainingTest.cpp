#include "Combat/GHTrainingBeast.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Abilities/GHAbilities.h"
#include "AbilitySystemComponent.h"
#include "Components/BoxComponent.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Planet/GHHomeScene.h"
#include "Planet/GHPlanetCharacter.h"
#include "Planet/GHPlanetMovement.h"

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
    Step.Action = EGHTraversal::Roll;
    Step.Elapsed = FGHTravelStep::Duration(Step.Action) * .5f;
    TestTrue(TEXT("翻滚中段免伤且保留参战资格"), Until(Phase::Strike) && Beast->Counterattacks() == 2 &&
        Walker->Health() == 100 && Beast->Participants.Num() == 1);
    Step.Elapsed = FGHTravelStep::Duration(Step.Action) * .9f;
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
    TestTrue(TEXT("准备蓄力"), Walker->Actions().BeginCharge(1, Beast->Encounter()));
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
    TestTrue(TEXT("蓄力刚开始不能伪报满力伤害"), Walker->Actions().BeginCharge(2, Beast->Encounter()) &&
        !Walker->TryAttack(Beast, 60) && Beast->Health() == 60 && Walker->Actions().Current() == EGHMotion::Charge);
    TestTrue(TEXT("服务端按当前蓄力时间结算重击"), Walker->TryAttack(Beast, 30) && Beast->Health() == 30 &&
        Walker->Actions().Current() == EGHMotion::Heavy);
    Walker->Actions().Clear();
    TestTrue(TEXT("再次重击击败训练兽"), Walker->Actions().BeginCharge(3, Beast->Encounter()) &&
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
    return true;
}
#endif
