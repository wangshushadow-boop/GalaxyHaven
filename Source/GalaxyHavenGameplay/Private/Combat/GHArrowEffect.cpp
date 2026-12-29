#include "Combat/GHArrowEffect.h"
#include "Combat/GHCombatTargets.h"
#include "Combat/GHCombatTarget.h"
#include "Debug/GHDebug.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Planet/GHPlanetCharacter.h"

bool FGHArrowEffect::Valid() const
{
    if (Kind == EKind::None) return !Power && !DurationMs && !IntervalMs && MaxStacks == 1;
    if (Kind != EKind::Poison && Kind != EKind::Fire) return false;
    using namespace GH::Debug;
    const bool bFire = Kind == EKind::Fire;
    return Def(bFire ? P::BowFirePower : P::BowPoisonPower).Accepts(Power) &&
        Def(bFire ? P::BowFireDurationMs : P::BowPoisonDurationMs).Accepts(DurationMs) &&
        Def(bFire ? P::BowFireIntervalMs : P::BowPoisonIntervalMs).Accepts(IntervalMs) &&
        (bFire ? MaxStacks == 1 : Def(P::BowPoisonMaxStacks).Accepts(MaxStacks)) &&
        DurationMs > IntervalMs && Power <= MAX_int32 / MaxStacks;
}

FGHArrowSource::FGHArrowSource(AGHPlanetCharacter& Character)
    : Pawn(&Character), Life(Character.Actions().Life()), Session(Character.ArrowSession)
{
}

AGHPlanetCharacter* FGHArrowSource::Get() const
{
    auto* Player = Pawn.Get();
    return Player && Player->ArrowSession == Session && Player->Actions().Life() == Life &&
        Player->Health() > 0 && Player->IsPlayerControlled() ? Player : nullptr;
}

void AGHPlanetCharacter::EndArrowEffects()
{
    // 仅在倒地或失控前查找一次。状态仍由受击目标持有，不在射手侧维护第二份列表。
    auto* World = GetWorld();
    if (!HasAuthority() || !Health() || !IsPlayerControlled() || !World || World->bIsTearingDown) return;
    const FGHArrowSource Ending(*this);
    if (auto* Registry = World->GetSubsystem<UGHCombatTargets>())
        Registry->Visit([&](AActor&, IGHCombatTarget& Target){ Target.SettleEffects(&Ending); });
    if (auto* Game = World->GetGameState<AGHGalaxyGameState>())
        Game->Planet().Structures().AdvanceBurns(&Ending);
}

void FGHArrowStatus::Apply(const FGHArrowSource& Shooter, const FGHArrowEffect& Effect, int64 Now, uint64& Serial)
{
    if (!Stacks)
    {
        Instance = ++Serial;
        Source = Shooter;
        Rules = Effect;
        StartMs = Now;
        NextMs = Now + Rules.IntervalMs;
    }
    // 刷新保留原实例、来源和跳点。火焰固定一层，多人点燃同一件也只延时。
    Stacks = FMath::Min(Stacks + 1, Rules.MaxStacks);
    EndMs = FMath::Max(EndMs, Now + Effect.DurationMs);
}
