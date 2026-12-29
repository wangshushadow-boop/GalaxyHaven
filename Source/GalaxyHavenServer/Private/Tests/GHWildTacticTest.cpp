#include "Planet/GHWildlife.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Combat/GHImpactEvent.h"
#include "Components/BoxComponent.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "GameFramework/PlayerController.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Tests/GHPlanetTestStage.h"
#include "Planet/GHHomeScene.h"
#include "Planet/GHPlanetCharacter.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHWildTacticTest, "GalaxyHaven.Server.WildTacticSimulation",
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHWildTacticTest::RunTest(const FString&)
{
    using P = EGHWildPhase;
    using C = EGHWildChoice;
    UWorld* World = nullptr;
    for (const auto& Context : GEngine->GetWorldContexts())
        if (Context.World() && Context.World()->GetNetMode() == NM_DedicatedServer) World = Context.World();
    if (!TestNotNull(TEXT("专用服世界"), World)) return false;
    auto* AI = World->GetSubsystem<UGHWildlife>();
    auto* Game = World->GetGameState<AGHGalaxyGameState>();
    auto* Catalogs = Game ? Game->FindComponentByClass<UGHWorldCatalogs>() : nullptr;
    if (!TestTrue(TEXT("野兽服务和物种目录就绪"), AI && Catalogs)) return false;

    return GH::PlanetTests::OnStage(*this, *World, [this, World, AI, Catalogs](AGHHomeScene*, FVector Origin)
    {
        // 同一场景、同一物种只替换策略。同步模拟期间不发布目录，离开作用域自动恢复。
        auto* Species = Catalogs->MonsterCatalog.Entries.FindByPredicate([](const auto& Row){ return Row.Id == 6101; });
        if (!TestTrue(TEXT("正式荒原狼使用猎手策略"), Species && Species->Brain == EGHMonsterBrain::Hunter))
            return false;
        TGuardValue<EGHMonsterBrain> Cautious(Species->Brain, EGHMonsterBrain::CautiousHunter);
        auto* Stage = World->SpawnActor<AActor>();
        auto* Controller = World->SpawnActor<APlayerController>();
        auto* Player = World->SpawnActor<AGHPlanetCharacter>(Origin + FVector(650,0,0), FRotator::ZeroRotator);
        auto* Beast = World->SpawnActor<AGHWildBeast>(Origin - FVector(0,0,5), FRotator::ZeroRotator);
        ON_SCOPE_EXIT
        {
            for (AActor* Actor : TArray<AActor*>{Player, Controller, Beast, Stage})
                if (IsValid(Actor)) Actor->Destroy();
        };
        if (!TestTrue(TEXT("按目录生成谨慎狼"), Stage && Controller && Player && IsValid(Beast) &&
            Beast->MonsterId() == Species->Id && Beast->HealthLimit() == 80)) return false;
        Controller->Possess(Player);
        auto* Floor = NewObject<UBoxComponent>(Stage);
        Floor->InitBoxExtent(FVector(3000,3000,10));
        Floor->SetWorldLocation(Origin - FVector(0,0,100));
        Floor->SetCollisionObjectType(ECC_WorldStatic);
        Floor->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
        Floor->SetCollisionResponseToAllChannels(ECR_Block);
        Floor->ComponentTags.Add(TEXT("HomeSurface"));
        Floor->RegisterComponent();

        UGHWildlife::FWalker Walker;
        Walker.Beast = Beast;
        Walker.Home = Beast->GetActorLocation() - FVector(650,0,0);
        AGHPlanetCharacter* Candidates[]{Player};
        const auto Tick = [&] { AI->Simulate(Walker, Candidates); };
        const auto Hit = [&](int32 Power)
        {
            FGHImpactEvent Event;
            Event.Source = EGHImpactSource::Melee;
            Event.Life = Player->Actions().Life();
            Event.Encounter = Beast->Encounter();
            return Beast->Strike(*Player, Power, Event);
        };
        Tick();
        TestTrue(TEXT("索敌本步不移动或提前选招"), Beast->Phase() == P::Chase && !Walker.Choice);
        if (!Hit(16)) return false;
        Tick();
        const double Until = Walker.CommitUntil;
        TestTrue(TEXT("八成生命向玩家追击"), Walker.Choice == C::Pursue && Beast->GetActorLocation().X > Origin.X);
        Tick();
        TestTrue(TEXT("普通步保留原决定且不延期"), Walker.Choice == C::Pursue && Walker.CommitUntil == Until);

        const FVector Before = Beast->GetActorLocation();
        if (!Hit(48)) return false;
        Tick();
        TestTrue(TEXT("两成生命受击后重选，探测退路没有额外位移"), Walker.Choice == C::Withdraw &&
            Beast->Phase() == P::Return && !Beast->Target() && Beast->GetActorLocation().Equals(Before, .1) &&
            Walker.CommitUntil == World->GetTimeSeconds() + 2.);
        Tick();
        TestTrue(TEXT("承诺期内忽略远处目标并回巢"), Beast->Phase() == P::Return &&
            Beast->GetActorLocation().X < Before.X && !Beast->Target());
        Walker.CommitUntil = World->GetTimeSeconds() - .01;
        Tick();
        TestTrue(TEXT("到期恢复索敌并丢弃旧决定"), Beast->Target() == Player && !Walker.Choice);
        Tick();
        Player->SetActorLocation(Beast->GetActorLocation() + FVector(150,0,0));
        Tick();
        TestTrue(TEXT("近身威胁能打断撤退"), Beast->Phase() == P::Chase && Beast->Target() == Player && !Walker.Choice);
        Tick();
        if (!TestTrue(TEXT("先自卫再考虑撤退"), Beast->Phase() == P::Windup && Hit(1))) return false;
        Tick();
        TestTrue(TEXT("预警中受伤不重选也不提前命中"), Beast->Phase() == P::Windup && Player->Health() == 100);

        Beast->TryApplyMeleeReaction(*Player, {400,0,650,15,true});
        Tick();
        TestTrue(TEXT("硬打断取消预警，受控时不选择"), Beast->Phase() == P::Chase && Beast->StaggerEnd() &&
            !Walker.Choice && Player->Health() == 100);
        AI->AdvancePush(Walker, Beast->StaggerEnd());
        Player->SetActorLocation(Origin + FVector(650,0,0));
        Tick();
        TestTrue(TEXT("解除控制后重选撤退"), Walker.Choice == C::Withdraw && Beast->Phase() == P::Return);
        Walker.Home = Beast->GetActorLocation();
        if (!Hit(1)) return false;
        Tick();
        TestTrue(TEXT("撤退中被击立即重新应战，已在巢内无退路"), Walker.Choice == C::Pursue &&
            Beast->Phase() == P::Chase && Beast->Target() == Player);
        // 首步跨完整个硬直，从距巢 120 厘米推到 160 厘米以外，落点允许撤退。
        Walker.Home = Beast->GetActorLocation() + FVector(120,0,0);
        Beast->TryApplyMeleeReaction(*Player, {400,72,650,12,true});
        Beast->Push.Started -= .4;
        Beast->StaggerUntil = World->GetTimeSeconds();
        Tick();
        TestTrue(TEXT("击退结束当步按实际落点选择撤退"), FVector::Distance(Beast->GetActorLocation(), Walker.Home) >= 160. &&
            Walker.Choice == C::Withdraw && Beast->Phase() == P::Return);
        if (!Hit(Beast->Health())) return false;
        Tick();
        TestTrue(TEXT("死亡清除战术和期限"), Beast->Phase() == P::Down && !Walker.Choice && !Walker.CommitUntil);
        return true;
    });
}
#endif
