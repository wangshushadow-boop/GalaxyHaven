#include "AI/GHGuardController.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AI/GHWildDecision.h"
#include "Engine/Engine.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "Inventory/GHInventoryComponent.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Planet/GHPlanetCharacter.h"
#include "Planet/GHWildBeast.h"
#include "Players/GHOnlineSession.h"
#include "Players/GHPlayerSession.h"
#include "Rewards/GHFieldHunt.h"
#include "Tests/GHCombatTargetProbe.h"
#include "Tests/GHPlanetTestStage.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHCombatGuardTest, "GalaxyHaven.Server.CombatGuard",
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHCombatGuardTest::RunTest(const FString&)
{
    UWorld* World = nullptr;
    for (const auto& Context : GEngine->GetWorldContexts())
        if (Context.World() && Context.World()->GetNetMode() == NM_DedicatedServer) World = Context.World();
    if (!TestNotNull(TEXT("专服试验场"), World)) return false;
    return GH::PlanetTests::OnStage(*this, *World, [this, World](AGHHomeScene*, FVector Origin)
    {
        using GH::Pack::EEntry;
        constexpr int32 Dash = GH::Skills::DefaultDash;
        const FVector Lane = Origin + FVector(0, 900, 0), Reach(130, 0, 0);
        auto* PC = World->SpawnActor<APlayerController>();
        auto* AI = World->SpawnActor<AGHGuardController>();
        auto* Player = World->SpawnActor<AGHPlanetCharacter>(Origin, FRotator::ZeroRotator);
        auto* Guard = World->SpawnActor<AGHPlanetCharacter>(Lane, FRotator::ZeroRotator);
        auto* First = World->SpawnActor<AGHWildBeast>(Origin + Reach, FRotator::ZeroRotator);
        auto* Second = World->SpawnActor<AGHWildBeast>(Lane + Reach, FRotator::ZeroRotator);
        auto* Probe = World->SpawnActor<AGHCombatTargetProbe>(Lane + Reach * .5, FRotator::ZeroRotator);
        ON_SCOPE_EXIT
        {
            for (AActor* Actor : TArray<AActor*>{Probe, First, Second, Guard, Player, AI, PC})
                if (IsValid(Actor)) Actor->Destroy();
        };
        if (!TestTrue(TEXT("双路对照场景就绪"), PC && AI && Player && Guard && First && Second && Probe)) return false;
        auto& Human = Player->Actions();
        auto& Moves = Guard->Actions();
        auto* Session = NewObject<UGHPlayerSession>(PC);
        Session->RegisterComponent();
        FGHSessionSnapshot Saved;
        Saved.Journal.Skills.RecordLearning(Dash);
        Session->RestorePlayer(MoveTemp(Saved));
        PC->Possess(Player);
        TestTrue(TEXT("未受控角色没有战斗授权，玩家不能自授 AI 权限"),
            !Guard->IsCombatant() && !Guard->GrantSkill(Dash) && !Guard->TryDash(Dash) &&
            !Guard->Hands().EquipMelee(EEntry::Sword) && !Moves.TryAIStrike(*Second) &&
            !Player->AuthorizeCombatAI(*PC, Dash) && !Human.TryAIStrike(*First));

        AI->Possess(Guard);
        if (!TestTrue(TEXT("守卫只使用指定技能和近战装备，不获得玩家会话或背包"),
            Guard->IsCombatAI() && Guard->KnowsDash(Dash) && !Guard->GrantSkill(3002) &&
            !Guard->TryDash(3002) && Guard->HeldItem() == EGHHeldItem::Sword &&
            !Guard->Hands().EquipMelee(EEntry::Bow) && !UGHInventoryComponent::ForPlayer(*Guard) &&
            !GH::Players::FindOnlineSession(Guard, World) && !Moves.Press(1, Second) &&
            !Moves.TryAIStrike(*Probe))) return false;

        for (auto* Pawn : {Player, Guard}) Pawn->GetCharacterMovement()->SetMovementMode(MOVE_Walking);
        const int32 Initial = Guard->Stamina();
        if (!TestTrue(TEXT("相同疾步在同一帧消耗、冷却相同，重复执行只扣一次"),
            Player->TryDash(Dash) && Guard->TryDash(Dash) && !Guard->TryDash(Dash) &&
            Guard->Stamina() < Initial && Player->Stamina() == Guard->Stamina() &&
            Guard->DashCooldownMs(Dash) > 0 && Guard->DashCooldownMs(Dash) == Player->DashCooldownMs(Dash))) return false;
        const int64 Cooldown = Guard->DashCooldownMs(Dash);
        Human.Clear();
        AI->UnPossess();
        if (!TestTrue(TEXT("解绑中断疾步并撤销权限"), !Guard->IsCombatAI() && !Moves.TryAIStrike(*Second) &&
            Moves.Current() == EGHMotion::Idle && !Guard->TryDash(Dash))) return false;
        AI->Possess(Guard);
        if (!TestTrue(TEXT("同一 AI 重新接管保留冷却，允许卸剑"),
            Guard->IsCombatAI() && Guard->DashCooldownMs(Dash) == Cooldown &&
            Guard->Hands().EquipMelee(EEntry::Empty))) return false;

        const int32 Before = Second->Health();
        if (!TestTrue(TEXT("玩家真实按压并松开"), Human.Press(1, First) &&
            Human.Release(1, First->Encounter(), First))) return false;
        AI->Decide();
        if (!TestTrue(TEXT("守卫自主选野兽，同一命中窗，无伪造按压或预测"),
            Moves.Active.Target.Get() == Second && !Moves.Authoritative.OriginPress && !Moves.IsPredicting() &&
            Moves.Authoritative.BeginMs == Human.Authoritative.BeginMs &&
            Moves.Authoritative.EndMs == Human.Authoritative.EndMs)) return false;
        const int64 End = Human.Now() + Human.Authoritative.EndMs;
        Human.AdvanceMelee(End);
        Moves.AdvanceMelee(End);
        Moves.AdvanceMelee(End);
        TestTrue(TEXT("一次命中，实伤一致，守卫不攻击其他目标"), First->Health() < Before &&
            First->Health() == Second->Health() && Probe->Hp == 120 && Moves.ImpactSequence == 1);
        const GH::AI::FPlayerRef Focus{Second->Target(), Second->TargetLife()};
        TestTrue(TEXT("受击野兽保留守卫为可反击目标"), Second->Phase() == EGHWildPhase::Chase &&
            Focus.Resolve(World) == Guard && Second->CanReach(*Guard));

        // 只登记守卫的贡献。临近的玩家没有参与本次野外委托，不能替守卫领取击败奖励。
        FGHFieldHunt Hunt;
        Hunt.Start(FGHFieldHuntRules{});
        FGHFieldHunt::FEncounter Encounter;
        Encounter.Open(First->Encounter());
        First->SetActorLocation(Lane + Reach);
        const FGHCombatSource Attacker(*Guard);
        const int32 Revision = Session->State().Revision;
        for (int32 Attempt = 0; First->Health() && Attempt < 8; ++Attempt)
        {
            Moves.Clear();
            if (!Moves.TryAIStrike(*First)) return false;
            Moves.AdvanceMelee(End);
            Hunt.Record(Encounter, *First, Attacker);
        }
        TestTrue(TEXT("守卫可参与战斗但没有玩家收益资格"), Attacker.Current() == Guard &&
            !Attacker.Recipient() && !First->Health() && Encounter.Contributions.IsEmpty());
        Hunt.Defeated(Encounter, *First, Attacker, World->GetTimeSeconds(), World->GetGameState<AGHGalaxyGameState>()->Catalogs());
        TestTrue(TEXT("无主击败只封存本次生命，不写入玩家委托和掉落"),
            !Encounter.Generation && Session->State().Revision == Revision && !Session->State().Loot.Pending);

        Moves.Clear();
        if (!TestTrue(TEXT("守卫换剑后起招"), Guard->Hands().EquipMelee(EEntry::Sword) &&
            Moves.TryAIStrike(*Second))) return false;
        Second->SetPhase(EGHWildPhase::Windup, Guard);
        AI->Decide();
        TestTrue(TEXT("挥剑期间只缓存格挡"), Moves.Authoritative.bGuardQueued);
        Moves.Authoritative.StartedMs -= Moves.Authoritative.DurationMs;
        Moves.TickMelee();
        TestTrue(TEXT("收招当帧举剑并招架野兽"), Moves.Current() == EGHMotion::Guard &&
            Guard->ReceiveCounterattack(*Second, Second->CounterInput()) == EGHDefenseOutcome::Parried);
        const int32 Remaining = Second->Health();
        Second->SetPhase(EGHWildPhase::Chase, Guard);
        AI->Decide();
        if (!TestTrue(TEXT("放下剑防后开始新攻击"), Moves.Active.Instance != 0)) return false;
        PC->Possess(Guard);
        Moves.AdvanceMelee(End);
        return TestTrue(TEXT("换人打断旧攻击并清除守卫权限、冷却与装备"),
            !Guard->IsCombatAI() && !Moves.Active.Instance && Guard->DashCooldownMs(Dash) == 0 &&
            Guard->HeldItem() == EGHHeldItem::Empty && !Moves.TryAIStrike(*Second) && Second->Health() == Remaining);
    });
}
#endif
