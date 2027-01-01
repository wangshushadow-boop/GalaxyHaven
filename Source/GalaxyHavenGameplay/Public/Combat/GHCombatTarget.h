#pragma once

#include "Combat/GHArrowEffect.h"
#include "UObject/Interface.h"
#include "GHCombatTarget.generated.h"

class AActor;
class AGHPlanetCharacter;
class AGHWildBeast;
class UWorld;
struct FGHImpactEvent;
struct FGHMeleeControl;
struct FGHMeleeShape;
struct FCollisionQueryParams;
enum class EGHImpactSource : uint8;

// 出手时锁定个人遭遇的实体和代次。普通目标可在攻击窗内自由进出。
struct GALAXYHAVENGAMEPLAY_API FGHTargetScope
{
    FGHTargetScope() = default;
    explicit FGHTargetScope(const AGHPlanetCharacter& Pawn);
    TWeakObjectPtr<AActor> Personal;
    int32 Generation = 0;
};

UINTERFACE(MinimalAPI, meta=(CannotImplementInterfaceInBlueprint))
class UGHCombatTarget : public UInterface
{
    GENERATED_BODY()
};

// 仅 Actor 对象跨网络，规则在本地从目标解析。目标决定准入、命中代理和实际受击。
class GALAXYHAVENGAMEPLAY_API IGHCombatTarget
{
    GENERATED_BODY()
public:
    virtual int32 Health() const = 0;
    virtual int32 Encounter() const = 0;
    virtual bool AllowsTarget(const AGHPlanetCharacter& Pawn, const FGHTargetScope* Scope) const { return true; }
    virtual bool CanReach(const AGHPlanetCharacter& Pawn) const = 0;
    virtual double MeleeRadius(const FGHMeleeShape& Shape) const = 0;
    virtual int32 TargetPriority(bool bFront) const { return bFront ? 0 : 2; }
    virtual uint32 TargetId() const = 0;
    virtual bool SettleEffects(const FGHArrowSource* Ending = nullptr) { return true; }
    // 补算旧伤害可能触发销毁或换代。通过后，出手方仍须复核自己的动作和准入。
    bool SettleContact(const AActor& Actor, int32 Generation);
    virtual bool Strike(AGHPlanetCharacter& Pawn, int32 Power, FGHImpactEvent& Event, int32 DrainBp) = 0;
    virtual void TryApplyMeleeReaction(const AGHPlanetCharacter&, const FGHMeleeControl&) {}
    virtual void RangedHit(AGHPlanetCharacter& Pawn, FVector Point, int32 Power, int32 ShotId, EGHImpactSource Source,
        FVector Direction, bool bHeavy, const FGHArrowEffect& Effect = {}) = 0;
};

namespace GH::Combat
{
    GALAXYHAVENGAMEPLAY_API int32 Generation(const AActor* Actor);
    GALAXYHAVENGAMEPLAY_API AGHWildBeast* IncomingBite(const AGHPlanetCharacter& Pawn);
    GALAXYHAVENGAMEPLAY_API IGHCombatTarget* Eligible(AActor* Actor, const AGHPlanetCharacter& Pawn,
        const FGHTargetScope* Scope = nullptr);
    GALAXYHAVENGAMEPLAY_API void VisitEligible(const AGHPlanetCharacter& Pawn, const FGHTargetScope* Scope,
        TFunctionRef<void(AActor&, IGHCombatTarget&)> Visit);
    struct FSightStats
    {
        int32 Candidates = 0;
        int32 Rays = 0;
    };

    GALAXYHAVENGAMEPLAY_API bool PrepareSight(UWorld& World);
    inline FVector PlayerEye(FVector Center, FVector Up) { return Center + Up * 50.; }
    GALAXYHAVENGAMEPLAY_API bool HasSightLine(UWorld& World, const FVector& Start, const FVector& End,
        const FCollisionQueryParams& Query, FSightStats* Stats = nullptr);
}
