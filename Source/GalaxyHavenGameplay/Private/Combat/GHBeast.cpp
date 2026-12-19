#include "Combat/GHBeast.h"
#include "Components/SceneComponent.h"
#include "Engine/World.h"
#include "Net/UnrealNetwork.h"
#include "Planet/GHPlanetCharacter.h"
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
    const FCollisionQueryParams Query(SCENE_QUERY_STAT(BeastSight), true, &Character);
    const FVector Eye = Character.GetActorLocation() + Character.GetActorUpVector() * 50.;
    return !GetWorld()->LineTraceTestByChannel(Eye, GetActorLocation(), ECC_Visibility, Query);
}

bool AGHPlanetCharacter::TryAttack(AGHBeast* Target, int32 Power)
{
    if (!HasAuthority() || !IsValid(Target) || !Target->Health() ||
        GetTraversal() != EGHTraversal::None || Power < 20 || Power > 60 ||
        !CanStrike(Power) || !Target->CanReach(*this)) return false;
    using namespace gametools::combat;
    const DamagePart Parts[]{{Power}};
    const auto Hit = resolve_strike({Parts}, {Target->Health()});
    if (Hit.status != HitStatus::Success) return false;
    OnStrike(Power);
    Target->HitBy(*this, Hit);
    return true;
}
