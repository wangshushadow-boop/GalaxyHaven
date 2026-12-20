#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "GHBeast.generated.h"

class AGHPlanetCharacter;
enum class EGHImpactSource : uint8;
namespace gametools::combat { struct StrikeResult; }

// 两类战斗目标共用生命代次、视线和命中结算，各自处理受击后的行为与奖励。
UCLASS(Abstract)
class GALAXYHAVENGAMEPLAY_API AGHBeast : public AActor
{
    GENERATED_BODY()
public:
    AGHBeast();
    void RangedHit(AGHPlanetCharacter& Pawn, FVector Point, int32 Power, int32 ShotId, EGHImpactSource Source,
        FVector Direction, bool bHeavy);
    int32 Health() const { return HitPoints; }
    int32 Encounter() const { return Generation; }
    virtual bool CanReceiveArrow(const AGHPlanetCharacter&) const { return true; }
    bool HasSight(const AGHPlanetCharacter& Character, double Range) const;
    virtual bool CanReach(const AGHPlanetCharacter& Character) const PURE_VIRTUAL(AGHBeast::CanReach, return false;);
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

protected:
    friend class AGHPlanetCharacter;
    friend class AGHArrow;
    virtual void ApplyRangedReaction(FVector Direction, uint8 Tier) PURE_VIRTUAL(AGHBeast::ApplyRangedReaction, );
    virtual void HitByArrow(AGHPlanetCharacter& Character, const gametools::combat::StrikeResult& Hit)
    {
        HitBy(Character,Hit);
    }
    virtual void HitBy(AGHPlanetCharacter& Character, const gametools::combat::StrikeResult& Hit)
        PURE_VIRTUAL(AGHBeast::HitBy, );
    UPROPERTY(Replicated) int32 HitPoints = 0;
    UPROPERTY(Replicated) int32 Generation = 1;

private:
    double RangedChainUntil = 0.;
    int32 RangedEncounter = 0;
    uint8 RangedChain = 0;
};
