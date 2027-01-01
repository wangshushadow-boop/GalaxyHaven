#include "AI/GHGuardController.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AI/GHWildDecision.h"
#include "Engine/Engine.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/RootMotionSource.h"
#include "Inventory/GHInventoryComponent.h"
#include "Journey/GHJourneyService.h"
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
        AGHPlanetCharacter* Player = World->SpawnActor<AGHExplorerCharacter>(Origin, FRotator::ZeroRotator);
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
        if (!TestTrue(TEXT("探索者按需配齐工具，守卫只持有人形共用能力"),
            Player->Ranged() && Player->Mount() && Player->AntiGravity() && Player->Construction() &&
            Player->WinchTool() && Player->TerrainTool() && !Guard->Ranged() && !Guard->Mount() &&
            !Guard->AntiGravity() && !Guard->Construction() && !Guard->WinchTool() && !Guard->TerrainTool() &&
            Guard->GetAbilitySystemComponent() && Guard->Health() == Player->Health() &&
            Guard->Stamina() == Player->Stamina() && !Guard->IsMounted() && !Guard->SeatRevision() &&
            !Guard->IsDrawingBow() && !Guard->IsReloading() && !Guard->IsUsingAntiGravity())) return false;
        auto& Human = Player->Actions();
        auto& Moves = Guard->Actions();
        TestTrue(TEXT("坐骑按装配开放，不改变共享的跳跃与交互"),
            Human.Allows(EGHMotion::Mount) && !Moves.Allows(EGHMotion::Mount) &&
            Human.Allows(EGHMotion::Jump) && Moves.Allows(EGHMotion::Jump) &&
            Human.Allows(EGHMotion::Interact) && Moves.Allows(EGHMotion::Interact));
        auto* Session = NewObject<UGHPlayerSession>(PC);
        Session->RegisterComponent();
        FGHSessionSnapshot Saved;
        Saved.Journal.Skills.RecordLearning(Dash);
        Session->RestorePlayer(MoveTemp(Saved));
        PC->Possess(Player);
        const auto& Catalog = World->GetGameState<AGHGalaxyGameState>()->Catalogs().Skills();
        const auto* Skill = Catalog.Find(Dash);
        const auto* Other = Catalog.Find(3002);
        if (!TestTrue(TEXT("测试目录含默认与非授权疾步"), Skill && Other)) return false;
        FGHJourneyRequest Intent;
        Intent.Action = EGHAction::Dash;
        Intent.DefinitionId = Dash;
        Intent.CatalogVersion = Catalog.Version;
        Intent.Motion.Capture(*Player);
        const auto PlayerDash = [&]{ return FGHJourneyService::Decide(*Session, Intent); };
        const auto Equip = [&](EEntry Entry) { return Guard->Hands().EquipLoadout(Entry, AI->WearEntries); };
        TestTrue(TEXT("未受控角色没有战斗授权，玩家不能自授 AI 权限"),
            !Guard->IsCombatant() && !Guard->GrantSkill(Dash) && !Guard->TryDash(FGHActorAuthority(*Guard), *Skill) &&
            !Equip(EEntry::Sword) && !Moves.TryAIStrike(*Second) &&
            !Player->AuthorizeCombatAI(*PC, Dash) && !Human.TryAIStrike(*First));

        AI->DashSkill = 0;
        AI->WearEntries = {uint8(EEntry::Armor), uint8(EEntry::Wood)};
        AI->Possess(Guard);
        if (!TestTrue(TEXT("首次配装失败不发放剑或默认护甲"), Guard->IsCombatAI() &&
            Guard->HeldItem() == EGHHeldItem::Empty && !Guard->Hands().Appearance())) return false;
        AI->UnPossess();
        AI->WearEntries = {uint8(EEntry::Armor), uint8(EEntry::Pack)};
        AI->Possess(Guard);
        if (!TestTrue(TEXT("纯近战守卫仅穿配置装备，不能学习或使用疾步"),
            Guard->IsCombatAI() && Guard->HeldItem() == EGHHeldItem::Sword && !Guard->KnowsDash(Dash) &&
            Guard->Hands().HasArmor() && (Guard->Hands().Worn() & (1u << uint8(GH::Pack::EWearSlot::Pack))) &&
            !AI->FindComponentByClass<UGHInventoryComponent>() && !Guard->FindComponentByClass<UGHInventoryComponent>() &&
            !Guard->GrantSkill(Dash) && !AI->TryDash(FGHActorAuthority(*Guard), *Second))) return false;
        const uint16 Equipped = Guard->Hands().Appearance();
        const uint8 Invalid[] = {uint8(EEntry::Helmet), uint8(EEntry::Wood)};
        if (!TestTrue(TEXT("后续穿戴件或手持物无效，原武器和穿戴整套保留"),
            !Guard->Hands().EquipLoadout(EEntry::Empty, Invalid) && !Guard->Hands().EquipLoadout(EEntry::Wood, {}) &&
            Guard->Hands().Appearance() == Equipped && Guard->HeldItem() == EGHHeldItem::Sword)) return false;
        Second->SetActorLocation(Lane + FVector(330, 0, 0));
        AI->Decide();
        if (!TestTrue(TEXT("可见但超出剑长，不起招、不产生命中事件"), Second->CanReach(*Guard) &&
            Moves.Current() == EGHMotion::Idle && !Moves.Active.Instance && !Moves.ImpactSequence)) return false;
        Second->SetActorLocation(Lane - Reach);
        if (!TestFalse(TEXT("原朝向无法命中背后野兽"), Moves.TryAIStrike(*Second))) return false;
        AI->Decide();
        if (!TestTrue(TEXT("自主转身后再按实际剑路出手"), Moves.Active.Target.Get() == Second &&
            Moves.Authoritative.bSword && Moves.Authoritative.StrikeDirection.X < -.99)) return false;
        const int32 SwordHealth = Second->Health();
        Moves.AdvanceMelee(Moves.Now() + Moves.Authoritative.EndMs);
        if (!TestTrue(TEXT("无疾步也能实际命中背后野兽"), Second->Health() < SwordHealth &&
            Moves.ImpactSequence == 1)) return false;
        Second->SetPhase(EGHWildPhase::Roam);
        AI->UnPossess();
        AI->MeleeEntry = uint8(EEntry::Empty);
        AI->WearEntries.Reset();
        AI->DashSkill = Dash;
        AI->Possess(Guard);
        const FGHActorAuthority GuardAction(*Guard);
        if (!TestTrue(TEXT("守卫只使用指定技能和近战装备，不获得玩家会话或背包"),
            Guard->IsCombatAI() && Guard->KnowsDash(Dash) && !Guard->GrantSkill(3002) &&
            !Guard->TryDash(GuardAction, *Other) && !AI->TryDash(FGHActorAuthority(*Player), *Second) &&
            Guard->HeldItem() == EGHHeldItem::Empty && !Guard->Hands().Appearance() &&
            !Equip(EEntry::Bow) && !UGHInventoryComponent::ForPlayer(*Guard) &&
            !GH::Players::FindOnlineSession(Guard, World) && !Moves.Press(1, Second) &&
            !Moves.TryAIStrike(*Probe))) return false;

        const int32 Initial = Guard->Stamina();
        for (auto* Pawn : {Player, Guard}) Pawn->GetCharacterMovement()->SetMovementMode(MOVE_Falling);
        Guard->SetActorRotation(FRotator(0, 180, 0));
        Second->SetPhase(EGHWildPhase::Windup, Guard);
        AI->Decide();
        if (!TestTrue(TEXT("空中响应预警失败，不转身、不消耗体力或触发冷却"),
            Guard->GetActorForwardVector().X < -.99 && Moves.Current() == EGHMotion::Idle &&
            PlayerDash() != EGHResult::Success && !AI->TryDash(GuardAction, *Second) &&
            Player->Stamina() == Initial && Guard->Stamina() == Initial &&
            !Player->DashCooldownMs(Dash) && !Guard->DashCooldownMs(Dash))) return false;
        for (auto* Pawn : {Player, Guard}) Pawn->GetCharacterMovement()->SetMovementMode(MOVE_Walking);
        auto Costly = *Skill;
        Costly.Cost = Initial + 1;
        for (auto* Pawn : {Player, Guard})
        {
            bool bExhausted = false;
            if (!TestTrue(TEXT("体力低于消耗时两方均拒绝，未提交动作、消耗和冷却"),
                !Pawn->TryDash(FGHActorAuthority(*Pawn), Costly, &bExhausted) && bExhausted &&
                Pawn->Actions().Current() == EGHMotion::Idle && Pawn->Stamina() == Initial &&
                !Pawn->DashCooldownMs(Dash))) return false;
        }
        Second->SetActorLocation(Lane - FVector(300, 0, 0));
        AI->Decide();
        if (!TestTrue(TEXT("仍在近战索敌范围但已超出扑咬距离，不浪费疾步"),
            Second->CanReach(*Guard) && Moves.Current() == EGHMotion::Idle && Guard->Stamina() == Initial)) return false;
        Second->SetActorLocation(Lane - Reach);
        Second->SetPhase(EGHWildPhase::Roam);
        AI->Decide();
        if (!TestTrue(TEXT("空手守卫先朝野兽出拳"), Moves.Current() == EGHMotion::Strike &&
            Moves.Authoritative.StrikeDirection.X < -.99)) return false;
        Second->SetPhase(EGHWildPhase::Windup, Guard);
        Moves.Authoritative.StartedMs -= Moves.Authoritative.EvadeFromMs - 1;
        AI->Decide();
        if (!TestTrue(TEXT("打断窗开启前不转身"), Moves.Current() == EGHMotion::Strike &&
            Guard->GetActorForwardVector().X < -.99 && Guard->Stamina() == Initial)) return false;
        --Moves.Authoritative.StartedMs;
        AI->Decide();
        const auto& Roots = Guard->GetCharacterMovement()->CurrentRootMotion.PendingAddRootMotionSources;
        if (!TestTrue(TEXT("疾步在打断窗开启时背离来敌，根运动与朝向一致"),
            Roots.Num() == 1 && Roots.Last().IsValid() &&
            Roots.Last()->GetScriptStruct() == FRootMotionSource_ConstantForce::StaticStruct() &&
            StaticCastSharedPtr<FRootMotionSource_ConstantForce>(Roots.Last())->Force.GetSafeNormal().X > .99)) return false;
        if (!TestTrue(TEXT("玩家与守卫同帧消耗和冷却一致，重复执行只扣一次"),
            Moves.Current() == EGHMotion::Dash && Guard->GetActorForwardVector().X > .99 &&
            PlayerDash() == EGHResult::Success &&
            PlayerDash() == EGHResult::Cooldown && !AI->TryDash(GuardAction, *Second) &&
            Guard->Stamina() == Initial - Skill->Cost && Player->Stamina() == Guard->Stamina() &&
            Moves.Authoritative.DurationMs == Skill->DurationMs && Human.Authoritative.DurationMs == Skill->DurationMs &&
            FMath::Abs(Guard->DashCooldownMs(Dash) - Skill->CooldownMs) <= 1 &&
            Guard->DashCooldownMs(Dash) == Player->DashCooldownMs(Dash))) return false;
        const int64 Cooldown = Guard->DashCooldownMs(Dash);
        Second->SetPhase(EGHWildPhase::Roam);
        Human.Clear();
        AI->UnPossess();
        if (!TestTrue(TEXT("解绑中断疾步并撤销权限"), !Guard->IsCombatAI() && !Moves.TryAIStrike(*Second) &&
            Moves.Current() == EGHMotion::Idle && !AI->TryDash(GuardAction, *Second))) return false;
        AI->Possess(Guard);
        if (!TestTrue(TEXT("同一 AI 重新接管保留冷却，空手配置不变"),
            Guard->IsCombatAI() && !GuardAction.Current() && !AI->TryDash(GuardAction, *Second) && Guard->DashCooldownMs(Dash) == Cooldown &&
            Guard->HeldItem() == EGHHeldItem::Empty)) return false;

        Second->SetActorLocation(Lane + Reach);
        Second->SetPhase(EGHWildPhase::Windup, Guard);
        AI->Decide();
        if (!TestTrue(TEXT("冷却中预警不让守卫背对敌人"), Guard->GetActorForwardVector().X > .99 &&
            Moves.Current() == EGHMotion::Idle && Guard->Stamina() == Initial - Skill->Cost)) return false;
        Second->SetPhase(EGHWildPhase::Roam);
        Second->SetActorLocation(Lane + FVector(200, 0, 0));
        AI->Decide();
        if (!TestTrue(TEXT("空手按拳击范围判定，不沿用剑长"), Second->CanReach(*Guard) &&
            Moves.Current() == EGHMotion::Idle && !Moves.Active.Instance)) return false;
        Second->SetActorLocation(Lane + Reach);
        const int64 PreviousImpacts = Moves.ImpactSequence;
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
            First->Health() == Second->Health() && Probe->Hp == 120 && Moves.ImpactSequence == PreviousImpacts + 1);
        const auto Focus = Second->TargetIntent();
        TestTrue(TEXT("受击野兽保留守卫为可反击目标"), Second->Phase() == EGHWildPhase::Chase &&
            GH::AI::ResolveCombatant(Focus, World) == Guard && Second->CanReach(*Guard));

        Human.Clear();
        Moves.Clear();
        auto* Bag = NewObject<UGHInventoryComponent>(PC);
        Bag->RegisterComponent();
        Bag->RestorePlayer({});
        Bag->BindEquipment(*Player);
        for (int32 I = 0; I < GH::Pack::Wearables; ++I)
            AI->WearEntries.Add(Bag->GetSnapshot().Layout.Slots[GH::Pack::Cells + I].Type);
        if (!TestTrue(TEXT("玩家与守卫同款装备的穿戴外观与手持一致"), Player->Hands().SetHeldEntry(EEntry::Sword) &&
            Equip(EEntry::Sword) && Guard->Hands().Appearance() == Player->Hands().Appearance() && Human.Press(2, First) &&
            Human.Release(2, First->Encounter(), First) && Moves.TryAIStrike(*Second))) return false;
        First->SetPhase(EGHWildPhase::Windup, Player);
        Second->SetPhase(EGHWildPhase::Windup, Guard);
        Human.SetSwordGuard(true, Human.Life());
        AI->Decide();
        if (!TestTrue(TEXT("双方只缓存格挡，出手快照一致且尚未消费招架"),
            Human.Authoritative.bGuardQueued && Moves.Authoritative.bGuardQueued &&
            Human.Active.Power == Moves.Active.Power && Human.Authoritative.EndMs == Moves.Authoritative.EndMs &&
            !Human.NextSwordParryMs && !Moves.NextSwordParryMs)) return false;
        const auto Finish = [](UGHActions& Actions)
        {
            Actions.Authoritative.StartedMs -= Actions.Authoritative.DurationMs;
            Actions.TickMelee();
        };
        const int32 AfterSword = Second->Health() - Moves.Active.Power;
        Finish(Human);
        Finish(Moves);
        if (!TestTrue(TEXT("收招当帧先结算原剑击，再举剑，招架与体力消耗一致"),
            First->Health() == Second->Health() && Second->Health() == AfterSword && Probe->Hp == 120 &&
            Human.Current() == EGHMotion::Guard && Moves.Current() == EGHMotion::Guard &&
            Human.NextSwordParryMs == Moves.NextSwordParryMs &&
            Player->ReceiveCounterattack(*First, First->CounterInput()) == EGHDefenseOutcome::Parried &&
            Guard->ReceiveCounterattack(*Second, Second->CounterInput()) == EGHDefenseOutcome::Parried &&
            Player->Stamina() == Guard->Stamina() && Player->Health() == Guard->Health())) return false;
        First->SetPhase(EGHWildPhase::Chase, Player);
        First->SetActorLocation(Lane - FVector(110, 0, 0));
        const int32 GuardSerial = Moves.Authoritative.Serial;
        AI->Decide();
        if (!TestTrue(TEXT("更近的非攻击目标不会让守卫撤防或刷新招架"),
            Moves.Current() == EGHMotion::Guard && Moves.Authoritative.Serial == GuardSerial &&
            Guard->GetActorForwardVector().X > .99)) return false;
        First->SetPhase(EGHWildPhase::Windup, Guard);
        Second->PhaseStart -= .1;
        AI->Decide();
        if (!TestTrue(TEXT("两侧同时预警，优先面向更早落下的一击"), Guard->GetActorForwardVector().X > .99)) return false;
        Moves.Clear();
        if (!Moves.TryAIStrike(*Second)) return false;
        AI->Decide();
        Second->SetActorLocation(Lane + FVector(300, 0, 0));
        AI->Decide();
        if (!TestTrue(TEXT("旧威胁退远后改防身后的新威胁，不改变原剑路"),
            Moves.Authoritative.bGuardQueued && Moves.QueuedGuard.Threat.Get() == First &&
            Guard->GetActorForwardVector().X > .99)) return false;
        Finish(Moves);
        if (!TestTrue(TEXT("收招后按新威胁转身格挡"),
            Moves.Current() == EGHMotion::Guard && Guard->GetActorForwardVector().X < -.99)) return false;
        First->SetPhase(EGHWildPhase::Chase, Player);
        Guard->SetActorRotation(FRotator::ZeroRotator);
        Second->SetActorLocation(Lane + Reach);
        Second->SetPhase(EGHWildPhase::Chase, Guard);
        Human.SetSwordGuard(false, Human.Life());
        Moves.SetSwordGuard(false, Moves.Life());
        if (!Player->Hands().SetHeldEntry(EEntry::Empty) || !Equip(EEntry::Empty)) return false;

        // 只登记守卫的贡献。临近的玩家没有参与本次野外委托，不能替守卫领取击败奖励。
        FGHFieldHunt Hunt;
        Hunt.Start(FGHFieldHuntRules{});
        FGHFieldHunt::FEncounter Encounter;
        Encounter.Open(First->Encounter());
        First->SetActorLocation(Lane + Reach);
        const FGHActorAuthority Attacker(*Guard);
        const int32 Revision = Session->State().Revision;
        for (int32 Attempt = 0; First->Health() && Attempt < 8; ++Attempt)
        {
            Moves.Clear();
            if (!Moves.TryAIStrike(*First)) return false;
            Moves.AdvanceMelee(End);
            Hunt.Record(Encounter, *First, Attacker);
        }
        TestTrue(TEXT("守卫可参与战斗但没有玩家收益资格"), Attacker.Current() == Guard &&
            !Attacker.Player() && !First->Health() && Encounter.Contributions.IsEmpty());
        Hunt.Defeated(Encounter, *First, Attacker, World->GetTimeSeconds(), World->GetGameState<AGHGalaxyGameState>()->Catalogs());
        TestTrue(TEXT("无主击败只封存本次生命，不写入玩家委托和掉落"),
            !Encounter.Generation && Session->State().Revision == Revision && !Session->State().Loot.Pending);

        Moves.Clear();
        if (!TestTrue(TEXT("守卫换剑后起招"), Equip(EEntry::Sword) &&
            Moves.TryAIStrike(*Second))) return false;
        Second->SetPhase(EGHWildPhase::Windup, Guard);
        AI->Decide();
        if (!TestTrue(TEXT("挥剑期间响应新的预警"), Moves.Authoritative.bGuardQueued)) return false;
        const int64 Parry = Moves.NextSwordParryMs;
        const int32 Remaining = Second->Health();
        Second->SetActorLocation(Lane + FVector(300, 0, 0));
        Finish(Moves);
        TestTrue(TEXT("收招前目标已离开，旧刀不追击，不对失效预警格挡"),
            !Moves.Authoritative.bGuardQueued && Moves.Current() == EGHMotion::Idle &&
            Moves.NextSwordParryMs == Parry && Second->Health() == Remaining && !Moves.TryAIStrike(*Second));
        Second->SetActorLocation(Lane + Reach);
        Second->SetPhase(EGHWildPhase::Chase, Guard);
        AI->Decide();
        if (!TestTrue(TEXT("目标返回后只执行新决定"), Moves.Active.Instance != 0)) return false;
        Second->SetPhase(EGHWildPhase::Windup, Guard);
        AI->Decide();
        Second->SetPhase(EGHWildPhase::Chase, Guard);
        Second->SetPhase(EGHWildPhase::Windup, Guard);
        Second->SetActorLocation(Lane - Reach);
        Finish(Moves);
        if (!TestTrue(TEXT("同一野兽的新预警不能沿用旧格挡"),
            !Moves.Authoritative.bGuardQueued && Moves.Current() == EGHMotion::Idle &&
            Second->CheckBite(*Guard) == EGHMissReason::None)) return false;
        Second->SetActorLocation(Lane + Reach);
        Moves.Clear();
        if (!Moves.TryAIStrike(*Second)) return false;
        PC->Possess(Guard);
        Moves.AdvanceMelee(End);
        if (!TestTrue(TEXT("换控保持原装配，允许近战且拒绝无组件的手持物"),
            Guard->IsPlayerControlled() && !Guard->Ranged() && !Guard->Construction() && !Guard->TerrainTool() &&
            Guard->Hands().CanEquip(EGHHeldItem::Sword) && !Guard->Hands().CanEquip(EGHHeldItem::Bow) &&
            !Guard->Hands().CanEquip(EGHHeldItem::Firearm) && !Guard->Hands().CanEquip(EGHHeldItem::Shovel) &&
            !Guard->Hands().CanEquip(EGHHeldItem::Drill) && !Guard->Hands().CanEquip(EGHHeldItem::BlockGun))) return false;
        TestTrue(TEXT("玩家接管同一角色后不会继承旧守卫的反击目标"),
            !GH::AI::ResolveCombatant(Focus, World) && Second->CheckBite(*Guard) == EGHMissReason::Invalid);
        return TestTrue(TEXT("换人打断旧攻击并清除守卫权限、冷却与装备"),
            !Guard->IsCombatAI() && !Moves.Active.Instance && Guard->DashCooldownMs(Dash) == 0 &&
            Guard->HeldItem() == EGHHeldItem::Empty && !Moves.TryAIStrike(*Second) && Second->Health() == Remaining);
    });
}
#endif
