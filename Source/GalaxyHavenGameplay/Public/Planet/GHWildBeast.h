#pragma once

#include "CoreMinimal.h"
#include "Combat/GHBeast.h"
#include "Planet/GHWildTactic.h"
#include "GHWildBeast.generated.h"

class UGHWildBrain;

UENUM()
enum class EGHWildPhase : uint8 { Roam, Chase, Windup, Recover, Return, Down };

// 编号归属专服会话中的种群槽位。休眠后重新创建实体时保留编号和生命代次。
UCLASS()
class GALAXYHAVENGAMEPLAY_API AGHWildBeast final : public AGHBeast
{
    GENERATED_BODY()
public:
    static constexpr double BodyHeight = 85.;
    const FGHMonsterDefinition* Definition() const;
    int32 MonsterId() const { return DefinitionId; }
    int32 HealthLimit() const { return LifeHealth; }
    TOptional<EGHWildChoice> ChooseTactic(const FGHWildChoiceInput& Input);
    virtual void TryApplyMeleeReaction(const AGHPlanetCharacter& Attacker, const FGHMeleeControl& Rules) override;
    virtual double MeleeRadius(const FGHMeleeShape& Shape) const override;
    virtual uint32 TargetId() const override { return GetNumber(); }
    double StaggerEnd() const { return StaggerUntil; }
    virtual FGHCounterInput CounterInput() const override;
    AGHWildBeast();
    uint8 GetNumber() const { return Number; }
    EGHWildPhase Phase() const { return CurrentPhase; }
    AGHPlanetCharacter* Target() const { return Focus.Get(); }
    int32 TargetLife() const { return FocusLife; }
    bool FocusedOn(const AGHPlanetCharacter* Player, int32 Life) const { return Target() == Player && FocusLife == Life; }
    double Started() const { return PhaseStart; }
    double Duration() const { return PhaseDuration; }
    const TOptional<double>& HealClock() const { return HealAfter; }
    bool BiteResolving() const { return bResolvingBite; }
    bool ConsumeNewTarget() { const bool bNew = bNewTarget; bNewTarget = false; return bNew; }
    struct FResume
    {
        int32 Health = 0, Limit = 0, Generation = 1;
        EGHWildPhase Phase = EGHWildPhase::Roam;
        double Started = 0., Length = 0.;
        TOptional<double> Heal;
    };
    void Resume(const FResume& State);
    void Respawn(int32 HealthLimit);
    void SetPhase(EGHWildPhase Next, AGHPlanetCharacter* NewTarget = nullptr);
    bool TacticPending() const { return bReconsiderTactic; }
    void ClearTactic() { bReconsiderTactic = false; }
    bool NewTargetPending() const { return bNewTarget; }
    bool BeginBite() { if (bResolvingBite) return false; bResolvingBite = true; return true; }
    void EndBite() { bResolvingBite = false; }
    bool HealTick(double Now);
    double ProvokedUntilAt() const { return ProvokedUntil; }
    void ClearStagger() { StaggerUntil = 0.; }
    const TOptional<FVector>& Known() const { return LastKnown; }
    void Remember(const FVector& Point) { LastKnown = Point; }
    double AttackReach() const { return AttackRange; }
    virtual bool CanReach(const AGHPlanetCharacter& Character) const override;
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
    DECLARE_DELEGATE_TwoParams(FOnDirectHit, AGHWildBeast&, const FGHCombatSource&);
    FOnDirectHit DirectHit;
    DECLARE_DELEGATE_ThreeParams(FOnDefeated, AGHWildBeast&, const FGHCombatSource&, double);
    FOnDefeated Defeated;
    DECLARE_DELEGATE_OneParam(FOnWindupEnded, AGHWildBeast&);
    FOnWindupEnded WindupEnded;
    struct FPush
    {
        FVector Direction = FVector::ZeroVector;
        double Started = 0., GuardUntil = 0.;
        double Distance = 0., Moved = 0., Step = 0.;
        int32 Encounter = 0;
    };
    FPush Push;

    DECLARE_MULTICAST_DELEGATE_OneParam(FOnAppeared, AGHWildBeast&);
    static FOnAppeared Appeared;

private:
    friend class FGHWildFightTest;
    friend class FGHCombatGuardTest;
    friend class FGHWildPopulationTest;
    friend class FGHWildTacticTest;
    friend class FGHSurfacePathTest;
    friend class FGHPackCoordinatorTest;
    friend class FGHArcheryTest;
    virtual void BeginPlay() override;
    virtual void RecordHit(const FGHCombatSource& Source, int32 Applied, bool bRanged) override;
    virtual void NotifyDefeat(const FGHCombatSource& Killer, double DefeatTime) override;
    virtual void ApplyControl(FVector Direction, const FGHMeleeControl& Rules) override;
    UPROPERTY(Replicated) EGHWildPhase CurrentPhase = EGHWildPhase::Roam;
    UPROPERTY(Replicated) TObjectPtr<AGHPlanetCharacter> Focus;
    int32 FocusLife = 0;
    // 受击可在两次模拟之间换人，下一步读取追击状态前先让种群清理旧路径。
    bool bNewTarget = false;
    // 只有需要在多个选项间取舍的野兽才创建实例。直接受击只请求下个自由步重新选择。
    UPROPERTY(Transient) TObjectPtr<UGHWildBrain> Brain;
    bool bReconsiderTactic = false;
    // 只有服务端推进击退。观察端仅需要硬直截止时刻和原有移动复制。
    UPROPERTY(Replicated) double StaggerUntil = 0.;
    double ProvokedUntil = 0.;
    // 远程受伤后，记录下次允许恢复生命的专服时间，满血或死亡时清除。
    TOptional<double> HealAfter;
    TOptional<FVector> LastKnown;
    double PhaseStart = 0.;
    double PhaseDuration = 0.;
    double AttackRange = 0.;
    int32 AttackPower = 0;
    bool bResolvingBite = false;
    UPROPERTY(Replicated) int32 LifeHealth = 0;
    UPROPERTY(Replicated) int32 DefinitionId = 0;
    UPROPERTY(Replicated)
    uint8 Number = 0;
};
