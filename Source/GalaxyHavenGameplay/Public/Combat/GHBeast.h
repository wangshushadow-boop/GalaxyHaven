#pragma once

#include "CoreMinimal.h"
#include "Combat/GHArrowEffect.h"
#include "Combat/GHTrainingRules.h"
#include "Engine/TimerHandle.h"
#include "GameFramework/Actor.h"
#include "GHBeast.generated.h"

class AGHPlanetCharacter;
struct FCollisionQueryParams;
struct FGHImpactEvent;
enum class EGHImpactSource : uint8;
namespace gametools::combat { struct StrikeResult; }

namespace GH::Combat
{
    // 候选可能被生命、距离等条件提前淘汰。只在执行实际视线查询时累计射线。
    struct FSightStats
    {
        int32 Candidates = 0;
        int32 Rays = 0;
    };

    // 专服在一批战斗视线判定前结清旧火。结构变化会同步通知，调用方需复核持有的动作。
    GALAXYHAVENGAMEPLAY_API bool PrepareSight(UWorld& World);
    // 出生探测与感知共用眼高。近战从实际出手点另测一条线。
    inline FVector PlayerEye(FVector Center, FVector Up) { return Center + Up * 50.; }
    GALAXYHAVENGAMEPLAY_API bool HasSightLine(UWorld& World, const FVector& Start, const FVector& End,
        const FCollisionQueryParams& Query, FSightStats* Stats = nullptr);
}

// 反击只提供攻击方的规则。护甲是否穿戴、格挡和闪避仍由角色在接触时判断。
struct FGHCounterInput
{
    int32 Power = 0;
    FGHGuardRules Guard;
    TOptional<int32> PracticeArmor; // 仅练习模式有值，零护甲也是有效配置。
    int32 Volley = 0;
};

// 两类战斗目标共用生命代次、视线和命中结算，各自处理受击后的行为与奖励。
UCLASS(Abstract)
class GALAXYHAVENGAMEPLAY_API AGHBeast : public AActor
{
    GENERATED_BODY()
public:
    AGHBeast();
    void RangedHit(AGHPlanetCharacter& Pawn, FVector Point, int32 Power, int32 ShotId, EGHImpactSource Source,
        FVector Direction, bool bHeavy, const FGHArrowEffect& Effect = {});
    int32 Health() const { return HitPoints; }
    int32 Encounter() const { return Generation; }
    // 最早尚未结算的毒跳时刻（世界秒），可能早于当前帧。
    TOptional<double> NextPoisonTime() const;
    // 返回 false 时本次接触的目标已倒地、换代或销毁。
    bool SettlePoison(const FGHArrowSource* Ending = nullptr);
    virtual bool CanReceiveArrow(const AGHPlanetCharacter&, const FGHTrainingEncounter*) const { return true; }
    bool HasSight(const AGHPlanetCharacter& Character, double Range, GH::Combat::FSightStats* Stats = nullptr) const;
    // 候选攻击站位使用与实体感知相同的距离和遮挡规则，不移动实体。
    bool HasSightFrom(const FVector& Position, const AGHPlanetCharacter& Character, double Range,
        GH::Combat::FSightStats* Stats = nullptr) const;
    virtual bool CanReach(const AGHPlanetCharacter& Character) const PURE_VIRTUAL(AGHBeast::CanReach, return false;);
    virtual FGHCounterInput CounterInput() const PURE_VIRTUAL(AGHBeast::CounterInput, return {};);
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

protected:
    friend class UGHActions;
    void ClearPoison();
    virtual void EndPlay(const EEndPlayReason::Type Reason) override;
    bool Strike(AGHPlanetCharacter& Pawn, int32 Power, FGHImpactEvent& Event, int32 DrainBp = 0);
    void CommitHit(AGHPlanetCharacter& Pawn, const gametools::combat::StrikeResult& Hit,
        FGHImpactEvent& Event, int32 DrainBp = 0);
    virtual void ApplyRangedReaction(FVector Direction, uint8 Tier) PURE_VIRTUAL(AGHBeast::ApplyRangedReaction, );
    virtual void RecordHit(AGHPlanetCharacter& Character, int32 Applied, bool bRanged) PURE_VIRTUAL(AGHBeast::RecordHit, );
    virtual void NotifyDefeat(AGHPlanetCharacter& Killer, double DefeatTime) PURE_VIRTUAL(AGHBeast::NotifyDefeat, );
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
    void ApplyPoison(AGHPlanetCharacter& Shooter, const FGHArrowEffect& Effect);

    double RangedChainUntil = 0.;
    int32 RangedEncounter = 0;
    uint8 RangedChain = 0;
};
