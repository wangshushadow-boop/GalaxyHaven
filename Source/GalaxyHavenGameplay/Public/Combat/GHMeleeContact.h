#pragma once

#include "CoreMinimal.h"
#include "Combat/GHImpactEvent.h"

class AGHPlanetCharacter;
class AGHTrainingBeast;
class AGHBeast;
namespace GH::Pack { enum class EEntry : uint8; }

// 每次按下只保存当前武器的几何。新按压、缓存和已起动的攻击独立持有快照。
struct FGHMeleeShape
{
    double ReachCm = 0., HalfAngleDeg = 0., OriginHeightCm = 0., HeightToleranceCm = 0.;
    double TrainingRadiusCm = 0., WildRadiusCm = 0.;
    int32 Revision = 0;
    uint8 WeaponEntry = 0;
    bool bSword = false;
    bool Matches(const AGHPlanetCharacter& Pawn) const;
};

struct FGHMeleeRules
{
    FGHMeleeShape Shape;
    FIntPoint Tap, Third, Light, Heavy, Full;
    FGHMeleeControl Weak, Mid, Strong;

    bool Read(const UWorld* World, GH::Pack::EEntry Entry);
    FIntPoint Window(uint8 Tier, uint8 Combo) const;
    FGHMeleeControl Control(uint8 Tier, uint8 Combo) const;
};

struct FGHMeleeContact
{
    EGHMissReason Reason = EGHMissReason::Invalid;
    FVector Point = FVector::ZeroVector;
    FVector Normal = FVector::ZeroVector;
    float DistanceCm = 0.f, HeightCm = 0.f, AngleDeg = 0.f;
};

namespace GH::Melee
{
    // 每次按下只选一次。没有目标也可出招，本段不会中途补选。
    GALAXYHAVENGAMEPLAY_API AGHBeast* SelectTarget(const AGHPlanetCharacter& Pawn, AGHTrainingBeast* Training);
    FVector Facing(const AGHPlanetCharacter& Pawn, const FVector& Up);
    FGHMeleeContact Probe(const FGHMeleeShape& Shape, const FVector& Center, const FVector& Up,
        const FVector& Forward, const FVector& Target, double Radius);
}
