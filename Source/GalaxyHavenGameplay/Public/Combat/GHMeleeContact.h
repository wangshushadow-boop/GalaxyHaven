#pragma once

#include "CoreMinimal.h"
#include "Combat/GHImpactEvent.h"

class AGHPlanetCharacter;
class AGHTrainingBeast;
class AGHWildBeast;

// 每次按下只保存当前武器的几何。新按压、缓存和已起动的攻击独立持有快照。
struct FGHMeleeShape
{
    double ReachCm = 0., HalfAngleDeg = 0., OriginHeightCm = 0., HeightToleranceCm = 0.;
    double TrainingRadiusCm = 0., WildRadiusCm = 0.;
    int32 Revision = 0;
    bool bSword = false;
};

struct FGHMeleeRules
{
    FGHMeleeShape Shape;
    FIntPoint Tap, Third, Light, Heavy, Full;
    FGHMeleeControl Weak, Mid, Strong;

    void Read(const UWorld* World, bool bSword);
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
    // 只在发起近战意图时选择。返回空且有有效训练兽时，沿用营地目标路径。
    GALAXYHAVENGAMEPLAY_API AGHWildBeast* SelectWild(const AGHPlanetCharacter& Pawn,
        const AGHTrainingBeast* Training);
    FVector Facing(const AGHPlanetCharacter& Pawn, const FVector& Up);
    FGHMeleeContact Probe(const FGHMeleeShape& Shape, const FVector& Center, const FVector& Up,
        const FVector& Forward, const FVector& Target, double Radius);
}
