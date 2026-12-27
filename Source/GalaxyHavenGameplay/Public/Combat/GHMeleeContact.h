#pragma once

#include "CoreMinimal.h"
#include "Combat/GHImpactEvent.h"

class AGHPlanetCharacter;
class AGHTrainingBeast;
class AGHBeast;
namespace GH::Pack { enum class EEntry : uint8; }

// 新按压、预输入和已起招的攻击各自持有武器与判定范围的快照。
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
    int32 DrainBp = 0;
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
    // 剑击仍以原片对齐的接触起点为准，按每段剑路分别调整扫过的时间和范围。
    struct FSwordCut
    {
        int32 FollowMs;
        double ExtraReachCm, ExtraAngleDeg;
    };
    FSwordCut SwordCut(bool Heavy, uint8 Combo);
    // 空手按下时选定目标，剑击只在完全挥空时用它定位未命中原因。
    GALAXYHAVENGAMEPLAY_API AGHBeast* SelectTarget(const AGHPlanetCharacter& Pawn, AGHTrainingBeast* Training);
    FVector Facing(const AGHPlanetCharacter& Pawn, const FVector& Up);
    FGHMeleeContact Probe(const FGHMeleeShape& Shape, const FVector& Center, const FVector& Up,
        const FVector& Forward, const FVector& Target, double Radius);
}
