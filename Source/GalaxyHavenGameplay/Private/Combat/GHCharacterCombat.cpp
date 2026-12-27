#include "Planet/GHPlanetCharacter.h"
#include "Abilities/GHAbilities.h"
#include "AbilitySystemComponent.h"
#include "Combat/GHTrainingBeast.h"
#include "Components/CapsuleComponent.h"
#include "Debug/GHDebug.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Planet/GHHomeScene.h"
#include "Planet/GHWildBeast.h"
#include "TimerManager.h"
#include <gametools/attributes/value.hpp>
#include <gametools/combat/contact.hpp>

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

bool AGHPlanetCharacter::CommitMelee(AGHBeast& Target, int32 Power, FGHImpactEvent& Event,
    const FGHMeleeControl& Control)
{
    if (!HasAuthority() || Power <= 0 || Target.Health() <= 0) return false;
    using namespace gametools::combat;
    const DamagePart Parts[]{{Power}};
    const auto Hit = resolve_strike({Parts}, {Target.Health()});
    if (Hit.status != HitStatus::Success) return false;
    Event.Damage(Hit);
    Target.ApplyHit(*this, Hit, Event.Source);
    if (Hit.applied > 0 && !Hit.downed_now)
        if (auto* Wild = Cast<AGHWildBeast>(&Target)) Wild->TryApplyMeleeReaction(*this, Control);
    return true;
}

void AGHPlanetCharacter::ReceiveCounterattack(const AGHBeast& Beast)
{
    using namespace gametools::attributes;
    using namespace gametools::combat;
    if (!HasAuthority() || Health() <= 0) return;
    if (GH::Debug::Enabled() && Actions().InvincibleLife == Actions().Life()) return;
    const auto* Training = Cast<AGHTrainingBeast>(&Beast);
    const bool bPractice = Training && UGHTrainingRules::PracticeEnabled();
    const auto Rules = Training ? Training->CounterRules() : FGHTrainingSnapshot(GetWorld());
    const auto* Wild = Cast<AGHWildBeast>(&Beast);
    const int32 Power = Wild ? Wild->BitePower() : Rules.CounterPower;
    const int32 GearDefense = bPractice && Rules.ArmorDefense >= 0 ? Rules.ArmorDefense : GH::Defaults::ArmorDefense;
    const Modifier Gear[]{{ModifierKind::Flat, Hands().HasArmor() ? GearDefense : 0}};
    const auto Armor = evaluate(0, Gear, 0, 100);
    if (Armor.status != ValueStatus::Success) return;

    auto& Moves = Actions();
    const auto& Frame = Moves.AuthorityFrame();
    const int64 Age = Moves.Now() - Frame.StartedMs;
    // 野怪和训练兽共用正面判定，普通持剑防御不依赖训练模式。
    const bool bGuard = Frame.Motion == EGHMotion::Guard && Age >= 0 && Age < Frame.DurationMs &&
        (Frame.bSword ? HeldItem() == EGHHeldItem::Sword : bPractice);
    // 已获准的防御沿用快照。配置无效时拒绝新招，普通反击仍按基准值结算。
    const FGHGuardRules DefaultGuard;
    const auto& Guard = bGuard ? Moves.Guard : Rules.Guard.Valid() ? Rules.Guard : DefaultGuard;
    const bool bFront = bGuard && Guard.Covers(GetActorLocation() - GH::Planet::HomeCenter,
        GetActorForwardVector(), Beast.GetActorLocation() - GetActorLocation());
    float Phase = 0.f;
    const bool bEvading = (GetTraversal(&Phase) == EGHTraversal::Roll && Phase >= .12f && Phase <= .82f) ||
        Moves.Current() == EGHMotion::Dash;
    const int32 Energy = Stamina();
    const int32 Poise = !bPractice ? 0 : Moves.Poise == INDEX_NONE ? Guard.InitialPoise : Moves.Poise;
    const Defense State{bEvading, bFront, bGuard && Age < Frame.ParryMs, bGuard, Energy, Poise};
    const int32 GuardCost = GH::Debug::Enabled() && Moves.InfiniteStaminaLife == Moves.Life() ? 0 : Guard.StaminaCost;
    const Impact Force = bPractice || bGuard ?
        Impact{true, true, GuardCost, Guard.ReductionBp, Guard.PoiseDamage} : Impact{};
    const DamagePart Parts[]{{Power, Armor.value}};
    const auto Result = resolve_contact({Parts}, {Health()}, State, Force);
    const auto& Hit = Result.hit;
    if (Hit.status != HitStatus::Success) return;

    const auto [DefenseResult, ImpactResult] = CounterOutcomes(Result.outcome);
    if (bPractice)
    {
        auto& Report = Moves.Counter;
        Report.Volley = Training->Counterattacks();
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
    const FVector Direction = Beast.GetActorLocation() - GetActorLocation();
    auto Event = FGHImpactEvent::Contact(*this, Beast, EGHImpactSource::Counter,
        GetActorLocation() + Direction.GetSafeNormal() * GetCapsuleComponent()->GetScaledCapsuleRadius(), Direction);
    Event.Damage(Hit);
    Event.Outcome = ImpactResult;
    if (Result.stamina_after != Energy)
    {
        Abilities->SetNumericAttributeBase(UGHVitals::GetStaminaAttribute(), Result.stamina_after);
        StartStaminaRecovery();
    }
    if (Hit.applied) Abilities->SetNumericAttributeBase(UGHVitals::GetHealthAttribute(), Hit.after.hp);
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
}

void AGHPlanetCharacter::ReturnToLanding()
{
    if (!HasAuthority() || Health() || Actions().LifeId == MAX_int32) return;
    GetWorldTimerManager().ClearTimer(ReturnTimer);
    if (DebugSprint() != 0.f) SetDebugSprint(0.f);
    ++Actions().LifeId;
    Actions().Poise = INDEX_NONE;
    Actions().Counter = {};
    // 在原安全落点附近重新检查地表，避开交战后新建的墙体、被挖空的落点和玩家。
    const FVector Origin = LandingPose.GetLocation();
    const FVector Up = (Origin - GH::Planet::HomeCenter).GetSafeNormal();
    const FCollisionQueryParams Query(SCENE_QUERY_STAT(TrainingReturn), true, this);
    for (int32 I = 0; I <= 16; ++I)
    {
        const FVector ProbeDirection = LandingPose.GetRotation().GetRightVector().RotateAngleAxis(45 * I, Up);
        const FVector Base = Origin + ProbeDirection * (I == 0 ? 0. : I <= 8 ? 220. : 500.);
        FHitResult Ground;
        if (!GetWorld()->LineTraceSingleByChannel(Ground, Base + Up * 1000., Base - Up * 1000., ECC_Visibility, Query) ||
            Up.Dot(Ground.ImpactNormal) < .8) continue;
        if (TeleportTo(Ground.ImpactPoint + Up * 102., LandingPose.Rotator())) break;
    }
    Abilities->SetNumericAttributeBase(UGHVitals::GetHealthAttribute(), float(GH::Debug::Read(GetWorld(),EGHParam::HealthLimit)));
    GetCharacterMovement()->SetMovementMode(MOVE_Falling);
    ForceNetUpdate();
}
