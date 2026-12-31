#pragma once

#include "CoreMinimal.h"
#include "Action/GHActorIntent.h"
#include "GHImpactEvent.generated.h"

class AActor;
class AGHPlanetCharacter;
namespace gametools::combat { struct StrikeResult; }

UENUM()
enum class EGHImpactSource : uint8 { Melee, Practice, Arrow, Counter, Firearm, Poison };
UENUM()
enum class EGHImpactOutcome : uint8 { Hit, Blocked, Parried, GuardBroken, Evaded, Miss, Cancelled };
UENUM()
enum class EGHMissReason : uint8 { None, Range, Height, Angle, Blocked, Invalid, Interrupted };

struct FGHMeleeControl
{
    int32 StaggerMs = 0, PushCm = 0, ControlGuardMs = 0, PushStepCm = 0;
    bool bInterrupt = false;
};

// 只传已经提交的结果。反击由受击玩家发布，其余由出手玩家发布。
USTRUCT()
struct GALAXYHAVENGAMEPLAY_API FGHImpactEvent : public FGHActionEpoch
{
    GENERATED_BODY()
    FGHImpactEvent() = default;
    explicit FGHImpactEvent(const FGHActionEpoch& Epoch) : FGHActionEpoch(Epoch) {}

    UPROPERTY() EGHImpactSource Source = EGHImpactSource::Melee;
    UPROPERTY() EGHImpactOutcome Outcome = EGHImpactOutcome::Hit;
    UPROPERTY() EGHMissReason Reason = EGHMissReason::None;
    UPROPERTY() TObjectPtr<AActor> Other;
    UPROPERTY() int32 Encounter = 0;
    UPROPERTY() int32 Instance = 0;
    UPROPERTY() int32 OriginPress = 0;
    UPROPERTY() int64 EventSeq = 0;
    UPROPERTY() int64 ServerMs = 0;
    UPROPERTY() uint8 Tier = 0;
    UPROPERTY() uint8 Combo = 0;
    UPROPERTY() uint8 Segment = 0;
    UPROPERTY() bool bSword = false;
    UPROPERTY() bool bDowned = false;
    UPROPERTY() int32 Applied = 0;
    UPROPERTY() int32 Absorbed = 0;
    UPROPERTY() FVector_NetQuantize10 Point = FVector::ZeroVector;
    UPROPERTY() FVector_NetQuantize10 LocalPoint = FVector::ZeroVector;
    UPROPERTY() FVector_NetQuantizeNormal Normal = FVector::UpVector;
    UPROPERTY() int32 RuleRevision = 0;
    UPROPERTY() float DistanceCm = 0;
    UPROPERTY() float HeightCm = 0;
    UPROPERTY() float AngleDeg = 0;
    // 近战回看沿用专服本次判定的触及距离、有效半角和目标半径（cm、度、cm）。
    UPROPERTY() FVector_NetQuantize10 MeleeSector = FVector::ZeroVector;

    static FGHImpactEvent Contact(AGHPlanetCharacter& Pawn, const AActor& Other,
        EGHImpactSource Kind, FVector Position, FVector Direction);
    void Damage(const gametools::combat::StrikeResult& Result);
};
