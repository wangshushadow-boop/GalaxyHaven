#include "Combat/GHBeast.h"
#include "Components/SceneComponent.h"
#include "Engine/World.h"
#include "Net/UnrealNetwork.h"
#include "Planet/GHPlanetCharacter.h"
#include "Planet/GHWildBeast.h"
#include <gametools/combat/strike.hpp>

AGHBeast::AGHBeast()
{
    SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("Body")));
    bReplicates = true;
    SetReplicateMovement(true);
}

void AGHBeast::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME(AGHBeast, HitPoints);
    DOREPLIFETIME(AGHBeast, Generation);
}

bool AGHBeast::HasSight(const AGHPlanetCharacter& Character, double Range) const
{
    if (!Character.IsPlayerControlled() || Character.Health() <= 0 || Character.GetWorld() != GetWorld() ||
        FVector::DistSquared(Character.GetActorLocation(), GetActorLocation()) > FMath::Square(Range)) return false;
    FCollisionQueryParams Query(SCENE_QUERY_STAT(BeastSight), true, &Character);
    Query.AddIgnoredActor(this);
    const FVector Eye = Character.GetActorLocation() + Character.GetActorUpVector() * 50.;
    return !GetWorld()->LineTraceTestByChannel(Eye, GetActorLocation(), ECC_Visibility, Query);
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
    Target.HitBy(*this, Hit);
    if (Hit.applied > 0 && !Hit.downed_now)
        if (auto* Wild = Cast<AGHWildBeast>(&Target)) Wild->TryApplyMeleeReaction(*this, Control);
    return true;
}

void AGHBeast::RangedHit(AGHPlanetCharacter& Pawn, FVector Point,
    int32 Power, int32 ShotId, EGHImpactSource Source, FVector Direction, bool bHeavy)
{
    if (!HasAuthority() || !Health()) return;
    using namespace gametools::combat;
    const DamagePart Parts[]{{Power}};
    const auto Result = resolve_strike({Parts},{Health()});
    if (Result.status != HitStatus::Success || Result.applied <= 0) return;

    // 以实际弹道计算受力方向。箭离弦后即使射手绕到背面或换枪，也不改变这一击。
    auto Event = FGHImpactEvent::Contact(Pawn, *this, Source, Point, -Direction);
    Event.Instance = ShotId;
    Event.Damage(Result);
    const double Now = GetWorld()->GetTimeSeconds();
    if (RangedEncounter != Encounter() || Now > RangedChainUntil) RangedChain = 0;
    RangedEncounter = Encounter();
    RangedChainUntil = Now + 1.25;
    Event.Tier = bHeavy ? 2 : RangedChain;
    RangedChain = Event.Tier == 2 ? 0 : Event.Tier + 1;
    HitByArrow(Pawn,Result);
    if (!Result.downed_now) ApplyRangedReaction(Direction,Event.Tier);
    Pawn.Actions().PublishImpact(Event);
}
