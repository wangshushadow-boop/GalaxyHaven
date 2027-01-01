#pragma once

#include "CoreMinimal.h"
#include "Combat/GHCombatTarget.h"
#include "Combat/GHTrainingRules.h"
#include "Engine/TimerHandle.h"
#include "Action/GHActorIntent.h"
#include "GameFramework/Actor.h"
#include "GHBeast.generated.h"

namespace gametools::combat { struct StrikeResult; }
// 两类野兽共用生命代次、视线和命中结算，各自处理受击后的行为与奖励。
UCLASS(Abstract)
class GALAXYHAVENGAMEPLAY_API AGHBeast : public AActor, public IGHCombatTarget
{
    GENERATED_BODY()
public:
    AGHBeast();
    virtual void RangedHit(AGHPlanetCharacter& Pawn, FVector Point, int32 Power, int32 ShotId, EGHImpactSource Source,
        FVector Direction, bool bHeavy, const FGHArrowEffect& Effect = {}) override;
    virtual int32 Health() const override { return HitPoints; }
    virtual int32 Encounter() const override { return Generation; }
    // 最早尚未结算的毒跳时刻（世界秒），可能早于当前帧。
    TOptional<double> NextPoisonTime() const;
    // 返回 false 时本次接触的目标已倒地、换代或销毁。
    virtual bool SettleEffects(const FGHArrowSource* Ending = nullptr) override;
    bool HasSight(const AGHPlanetCharacter& Character, double Range, GH::Combat::FSightStats* Stats = nullptr) const;
    // 候选攻击站位使用与实体感知相同的距离和遮挡规则，不移动实体。
    bool HasSightFrom(const FVector& Position, const AGHPlanetCharacter& Character, double Range,
        GH::Combat::FSightStats* Stats = nullptr) const;
    virtual bool CanReach(const AGHPlanetCharacter& Character) const override PURE_VIRTUAL(AGHBeast::CanReach, return false;);
    virtual double MeleeRadius(const FGHMeleeShape& Shape) const override PURE_VIRTUAL(AGHBeast::MeleeRadius, return 0.;);
    virtual uint32 TargetId() const override { return GetUniqueID(); }
    virtual FGHCounterInput CounterInput() const PURE_VIRTUAL(AGHBeast::CounterInput, return {};);
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

protected:
    void ClearPoison();
    virtual void EndPlay(const EEndPlayReason::Type Reason) override;
    virtual bool Strike(AGHPlanetCharacter& Pawn, int32 Power, FGHImpactEvent& Event, int32 DrainBp = 0) override;
    void CommitHit(AGHPlanetCharacter& Pawn, const gametools::combat::StrikeResult& Hit,
        FGHImpactEvent& Event, int32 DrainBp = 0);
    virtual void ApplyControl(FVector Direction, const FGHMeleeControl& Rules) PURE_VIRTUAL(AGHBeast::ApplyControl, );
    virtual void RecordHit(const FGHActorAuthority& Source, int32 Applied, bool bRanged) PURE_VIRTUAL(AGHBeast::RecordHit, );
    virtual void NotifyDefeat(const FGHActorAuthority& Killer, double DefeatTime) PURE_VIRTUAL(AGHBeast::NotifyDefeat, );
    UPROPERTY(Replicated) int32 HitPoints = 0;
    UPROPERTY(Replicated) int32 Generation = 1;

private:
    friend class FGHWildFightTest;
    struct FPoison : FGHArrowStatus
    {
        int32 Encounter = 0;
    };
    TArray<FPoison> Poisons;
    uint64 PoisonSerial = 0;
    FTimerHandle PoisonTimer;
    void AdvancePoison();
    void ApplyPoison(const FGHArrowSource& Shooter, const FGHArrowEffect& Effect);

    double RangedChainUntil = 0.;
    int32 RangedEncounter = 0;
    uint8 RangedChain = 0;
};
