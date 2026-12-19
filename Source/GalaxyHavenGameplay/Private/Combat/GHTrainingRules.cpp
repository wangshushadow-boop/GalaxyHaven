#include "Combat/GHTrainingRules.h"
#include "Misc/CommandLine.h"
#include <gametools/combat/damage.hpp>
#include <gametools/combat/hit_window.hpp>

bool UGHTrainingRules::PracticeEnabled()
{
#if WITH_DEV_AUTOMATION_TESTS
    static const bool bEnabled = FParse::Param(FCommandLine::Get(), TEXT("GHCombatTraining"));
    return bEnabled;
#else
    return false;
#endif
}

bool FGHGuardRules::Valid() const
{
    return DurationMs > 0 && ParryMs >= 0 && ParryMs <= DurationMs && HalfAngle >= 0. && HalfAngle <= 180. &&
        StaminaCost >= 0 && ReductionBp >= 0 && ReductionBp <= gametools::combat::full_bp &&
        InitialPoise >= 0 && PoiseDamage >= 0;
}

bool FGHGuardRules::Covers(FVector Up, FVector Forward, FVector Incoming) const
{
    if (!Up.Normalize()) return false;
    Forward = FVector::VectorPlaneProject(Forward, Up);
    Incoming = FVector::VectorPlaneProject(Incoming, Up);
    if (!Forward.Normalize() || !Incoming.Normalize()) return false;
    return Forward.Dot(Incoming) + UE_DOUBLE_SMALL_NUMBER >= FMath::Cos(FMath::DegreesToRadians(HalfAngle));
}

bool FGHMultiHitRules::Valid() const
{
    using namespace gametools::combat;
    const HitWindow Windows[]{{First.X, First.Y}, {Second.X, Second.Y}};
    HitSlice Slices[2];
    return Power > 0 && EvadeFromMs >= 0 && EvadeFromMs < DurationMs &&
        collect_hit_slices(Windows, DurationMs, 0, DurationMs, Slices).status == WindowStatus::Success;
}
