#pragma once

#include "CoreMinimal.h"
#include "Combat/GHBeast.h"
#include "Journey/GHQuestCatalog.h"
#include "GHWildBeast.generated.h"

struct FGHMeleeControl;

UENUM()
enum class EGHWildPhase : uint8 { Roam, Chase, Windup, Recover, Return, Down };

// 每次进入场景分配一组编号。移动由专用服决定，客户端只接收姿态并挂接模型。
UCLASS()
class GALAXYHAVENGAMEPLAY_API AGHWildBeast final : public AGHBeast
{
    GENERATED_BODY()
public:
    static constexpr double BodyHeight = 85.;
    const FGHMonsterDefinition* Definition() const;
    int32 MonsterId() const { return DefinitionId; }
    int32 HealthLimit() const { return LifeHealth; }
    void TryApplyMeleeReaction(const AGHPlanetCharacter& Attacker, const FGHMeleeControl& Rules);
    double StaggerEnd() const { return StaggerUntil; }
    int32 BitePower() const { return AttackPower; }
    AGHWildBeast();
    uint8 GetNumber() const { return Number; }
    EGHWildPhase Phase() const { return CurrentPhase; }
    AGHPlanetCharacter* Target() const { return Focus.Get(); }
    virtual bool CanReach(const AGHPlanetCharacter& Character) const override;
    static AGHWildBeast* Nearest(const AGHPlanetCharacter& Character);
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

    DECLARE_MULTICAST_DELEGATE_OneParam(FOnAppeared, AGHWildBeast&);
    static FOnAppeared Appeared;

private:
    friend class UGHWildlife;
    friend class FGHWildFightTest;
    friend class FGHArcheryTest;
    virtual void BeginPlay() override;
    virtual void HitBy(AGHPlanetCharacter& Character, const gametools::combat::StrikeResult& Hit) override;
    virtual void HitByArrow(AGHPlanetCharacter& Character, const gametools::combat::StrikeResult& Hit) override;
    virtual void ApplyRangedReaction(FVector Direction, uint8 Tier) override;
    void ApplyControl(FVector Direction, const FGHMeleeControl& Rules);
    void CommitHit(AGHPlanetCharacter& Character, int32 Remaining, bool bRanged);
    DECLARE_DELEGATE_TwoParams(FOnDefeated, AGHWildBeast&, AGHPlanetCharacter&);
    FOnDefeated Defeated;
    void SetPhase(EGHWildPhase Next, AGHPlanetCharacter* Player = nullptr);
    UPROPERTY(Replicated) EGHWildPhase CurrentPhase = EGHWildPhase::Roam;
    UPROPERTY(Replicated) TObjectPtr<AGHPlanetCharacter> Focus;
    int32 FocusLife = 0;
    // 只有服务端推进击退。观察端仅需要硬直截止时刻和原有移动复制。
    UPROPERTY(Replicated) double StaggerUntil = 0.;
    struct FPush
    {
        FVector Direction = FVector::ZeroVector;
        double Started = 0., GuardUntil = 0.;
        double Distance = 0., Moved = 0., Step = 0.;
        int32 Encounter = 0;
    };
    FPush Push;
    double ProvokedUntil = 0.;
    // 远程受伤后，记录下次允许恢复生命的专服时间，满血或死亡时清除。
    TOptional<double> HealAfter;
    FVector LastKnown = FVector::ZeroVector;
    double PhaseStart = 0.;
    double PhaseDuration = 0.;
    double AttackRange = 0.;
    int32 AttackPower = 0;
    UPROPERTY(Replicated) int32 LifeHealth = 0;
    UPROPERTY(Replicated) int32 DefinitionId = 0;
    UPROPERTY(Replicated)
    uint8 Number = 0;
};
