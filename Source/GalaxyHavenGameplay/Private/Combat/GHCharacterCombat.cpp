#include "Planet/GHPlanetCharacter.h"
#include "Abilities/GHAbilities.h"
#include "AbilitySystemComponent.h"
#include "Combat/GHCombatTarget.h"
#include "Components/CapsuleComponent.h"
#include "Debug/GHDebug.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Planet/GHGroundTransfer.h"
#include "Planet/GHPlanetFrame.h"
#include "TimerManager.h"
#include <gametools/attributes/value.hpp>
#include <gametools/combat/contact.hpp>
#include <gametools/combat/heal.hpp>

namespace
{
    // 训练报告与命中反馈来自同一次接触，保留各自的枚举和网络格式。
    TPair<EGHDefenseOutcome, EGHImpactOutcome> CounterOutcomes(gametools::combat::DefenseOutcome Outcome)
    {
        using enum gametools::combat::DefenseOutcome;
        switch (Outcome)
        {
        case Evaded: return {EGHDefenseOutcome::Evaded, EGHImpactOutcome::Evaded};
        case Parried: return {EGHDefenseOutcome::Parried, EGHImpactOutcome::Parried};
        case Blocked: return {EGHDefenseOutcome::Blocked, EGHImpactOutcome::Blocked};
        case GuardBroken: return {EGHDefenseOutcome::GuardBroken, EGHImpactOutcome::GuardBroken};
        case Hit: return {EGHDefenseOutcome::Hit, EGHImpactOutcome::Hit};
        default: return {EGHDefenseOutcome::Inactive, EGHImpactOutcome::Hit};
        }
    }
}

void AGHPlanetCharacter::DrainHealth(int32 Applied, int32 RateBp)
{
    if (!HasAuthority() || Applied <= 0 || RateBp <= 0 || RateBp > gametools::combat::full_bp) return;
    const int32 Amount = int32(int64(Applied) * RateBp / gametools::combat::full_bp);
    if (!Amount) return;
    const int32 Cap = int32(GH::Debug::Read(GetWorld(), EGHParam::HealthLimit));
    const auto Heal = gametools::combat::resolve_heal(Health(), Cap, Amount);
    if (Heal.restored <= 0) return;
    Abilities->SetNumericAttributeBase(UGHVitals::GetHealthAttribute(), Heal.hp_after);
    ForceNetUpdate();
}

EGHDefenseOutcome AGHPlanetCharacter::ReceiveCounterattack(const AActor& Attacker, const FGHCounterInput& Rules)
{
    using namespace gametools::attributes;
    using namespace gametools::combat;
    if (!HasAuthority() || Health() <= 0) return EGHDefenseOutcome::Inactive;
    if (GH::Debug::Enabled() && Actions().InvincibleLife == Actions().Life()) return EGHDefenseOutcome::Inactive;
    const auto* Source = IsValid(&Attacker) ? Cast<IGHCombatTarget>(&Attacker) : nullptr;
    if (!Source || Attacker.GetWorld() != GetWorld() || Source->Health() <= 0 || Source->Encounter() <= 0)
        return EGHDefenseOutcome::Inactive;
    const bool bPractice = Rules.PracticeArmor.IsSet();
    const int32 GearDefense = bPractice && *Rules.PracticeArmor >= 0 ? *Rules.PracticeArmor : GH::Defaults::ArmorDefense;
    const Modifier Gear[]{{ModifierKind::Flat, Hands().HasArmor() ? GearDefense : 0}};
    const auto Armor = evaluate(0, Gear, 0, 100);
    if (Armor.status != ValueStatus::Success) return EGHDefenseOutcome::Inactive;

    auto& Moves = Actions();
    const auto& Frame = Moves.AuthorityFrame();
    const int64 Age = Moves.Now() - Frame.StartedMs;
    // 野怪和训练兽共用正面判定，普通持剑防御不依赖训练模式。
    const bool bGuard = Frame.Motion == EGHMotion::Guard && Age >= 0 && Age < Frame.DurationMs &&
        (Frame.bSword ? HeldItem() == EGHHeldItem::Sword : bPractice);
    // 已获准的防御沿用快照。配置无效时拒绝新招，普通反击仍按基准值结算。
    const FGHGuardRules DefaultGuard;
    const auto& Guard = bGuard ? Moves.Guard : Rules.Guard.Valid() ? Rules.Guard : DefaultGuard;
    const bool bFront = bGuard && Guard.Covers(GH::Planet::FrameFor(GetWorld()).UpAt(GetActorLocation()),
        GetActorForwardVector(), Attacker.GetActorLocation() - GetActorLocation());
    float Phase = 0.f;
    const bool bEvading = (GetTraversal(&Phase) == EGHTraversal::Roll && Phase >= .12f && Phase <= .82f) ||
        Moves.Current() == EGHMotion::Dash;
    const int32 Energy = Stamina();
    const int32 Poise = !bPractice ? 0 : Moves.Poise == INDEX_NONE ? Guard.InitialPoise : Moves.Poise;
    const Defense State{bEvading, bFront, bGuard && Age < Frame.ParryMs, bGuard, Energy, Poise};
    const int32 GuardCost = GH::Debug::Enabled() && Moves.InfiniteStaminaLife == Moves.Life() ? 0 : Guard.StaminaCost;
    const Impact Force = bPractice || bGuard ?
        Impact{true, true, GuardCost, Guard.ReductionBp, Guard.PoiseDamage} : Impact{};
    const DamagePart Parts[]{{Rules.Power, Armor.value}};
    const int32 BeforeHealth = Health();
    const auto Result = resolve_contact({Parts}, {BeforeHealth}, State, Force);
    const auto& Hit = Result.hit;
    if (Hit.status != HitStatus::Success) return EGHDefenseOutcome::Inactive;

    if (Hit.downed_now)
    {
        // 写入零生命后来源即失效。先结清旧跳，防止本帧稍后的定时器丢掉应有的击败。
        const int32 Before = Source->Encounter();
        const uint32 Session = ArrowSession;
        EndArrowEffects();
        if (!IsValid(this) || ArrowSession != Session || Health() != BeforeHealth ||
            !IsValid(&Attacker) || Source->Encounter() != Before || !Source->Health()) return EGHDefenseOutcome::Inactive;
    }

    const auto [DefenseResult, ImpactResult] = CounterOutcomes(Result.outcome);
    if (bPractice)
    {
        auto& Report = Moves.Counter;
        Report.Volley = Rules.Volley;
        Report.Serial = Frame.Serial;
        Report.Applied = Hit.applied;
        Report.Outcome = DefenseResult;
        Report.bStaggered = Result.reaction == Reaction::Stagger;
        Report.bDowned = Hit.downed_now;
        Moves.Poise = Result.poise_after;
        UE_LOG(LogTemp, Display, TEXT("Training counter volley=%d serial=%d outcome=%s applied=%d hp=%d down=%d"),
            Report.Volley, Report.Serial, *StaticEnum<EGHDefenseOutcome>()->GetNameStringByValue(int64(Report.Outcome)),
            Hit.applied, Hit.after.hp, Hit.downed_now);
    }
    // 在破防或倒地清空动作之前保存攻守身份。预警不产生实击反馈。
    const FVector Direction = Attacker.GetActorLocation() - GetActorLocation();
    auto Event = FGHImpactEvent::Contact(*this, Attacker, EGHImpactSource::Counter,
        GetActorLocation() + Direction.GetSafeNormal() * GetCapsuleComponent()->GetScaledCapsuleRadius(), Direction);
    Event.Damage(Hit);
    Event.Outcome = ImpactResult;
    if (Result.stamina_after != Energy)
    {
        Abilities->SetNumericAttributeBase(UGHVitals::GetStaminaAttribute(), Result.stamina_after);
        StartStaminaRecovery();
    }
    if (Hit.applied) Abilities->SetNumericAttributeBase(UGHVitals::GetHealthAttribute(), Hit.after.hp);
    if (Result.outcome == DefenseOutcome::Parried && Frame.bSword)
        GH::Combat::GrantRiposte(*this, Guard);
    if (Result.reaction == Reaction::Stagger && bGuard) Moves.Clear();
    if (Hit.downed_now)
    {
        CancelActions();
        GetCharacterMovement()->DisableMovement();
        const float Delay = float(GH::Debug::Read(GetWorld(),EGHParam::RespawnMs) / 1000.);
        GetWorldTimerManager().SetTimer(ReturnTimer, this, &AGHPlanetCharacter::ReturnToLanding, Delay, false);
    }
    Moves.PublishImpact(Event);
    ForceNetUpdate();
    return DefenseResult;
}

void AGHPlanetCharacter::ReturnToLanding()
{
    if (!HasAuthority() || Health() || Actions().LifeId == MAX_int32) return;
    using namespace GH::Planet;
    // 目标区未就绪时保持倒地和原生命代次。原落点确已封死才尝试倒地处附近。
    auto Transfer = bReturnNearby ? EGroundTransfer::Blocked : TransferToGround(*this, LandingPose, true);
    if (Transfer == EGroundTransfer::Blocked)
    {
        Transfer = TransferToGround(*this, GetActorTransform(), true);
        bReturnNearby = Transfer == EGroundTransfer::Waiting;
    }
    if (Transfer != EGroundTransfer::Moved)
    {
        GetWorldTimerManager().SetTimer(ReturnTimer, this, &AGHPlanetCharacter::ReturnToLanding,
            Transfer == EGroundTransfer::Waiting ? .2f : 1.f, false);
        return;
    }
    GetWorldTimerManager().ClearTimer(ReturnTimer);
    if (DebugSprint() != 0.f) SetDebugSprint(0.f);
    ++Actions().LifeId;
    Actions().NextSwordParryMs = 0;
    Actions().Poise = INDEX_NONE;
    Actions().Counter = {};
    Abilities->SetNumericAttributeBase(UGHVitals::GetHealthAttribute(), float(GH::Debug::Read(GetWorld(),EGHParam::HealthLimit)));
    GetCharacterMovement()->SetMovementMode(MOVE_Falling);
    ForceNetUpdate();
}
