#pragma once

#include "Combat/GHCombatTarget.h"
#include "Combat/GHImpactEvent.h"
#include "Components/SceneComponent.h"
#include "GameFramework/Actor.h"
#include "GHCombatTargetProbe.generated.h"

// 两端的自动化测试共用无碰撞目标，刻意不继承野兽或依赖 AI。
UCLASS(MinimalAPI, NotPlaceable, NotBlueprintable, Transient)
class AGHCombatTargetProbe final : public AActor, public IGHCombatTarget
{
    GENERATED_BODY()
public:
    AGHCombatTargetProbe() { SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("Root"))); }

    int32 Hp = 120;
    int32 Generation = 1;
    bool bAllowed = true;
    bool bResetOnSettle = false;
    virtual int32 Health() const override { return Hp; }
    virtual int32 Encounter() const override { return Generation; }
    virtual uint32 TargetId() const override { return 1; }
    virtual bool AllowsTarget(const AGHPlanetCharacter&, const FGHTargetScope*) const override { return bAllowed; }
    virtual bool CanReach(const AGHPlanetCharacter&) const override { return true; }
    virtual double MeleeRadius(const FGHMeleeShape&) const override { return 25.; }
    virtual bool SettleEffects(const FGHArrowSource*) override
    {
        if (bResetOnSettle) ++Generation;
        return true;
    }
    virtual bool Strike(AGHPlanetCharacter&, int32 Power, FGHImpactEvent& Event, int32) override
    {
        Event.Applied = FMath::Min(Hp, Power);
        Hp -= Event.Applied;
        return true;
    }
    virtual void RangedHit(AGHPlanetCharacter&, FVector, int32 Power, int32, EGHImpactSource,
        FVector, bool, const FGHArrowEffect&) override { Hp -= FMath::Min(Hp, Power); }
};
