#pragma once

#include "CoreMinimal.h"
#include "AI/GHPackCoordinator.h"
#include "AI/GHSurfaceMovement.h"
#include "AI/GHWildNavigation.h"
#include "AI/GHWildCost.h"
#include "Rewards/GHFieldHunt.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "AI/GHWildCostRun.h"
#endif
#include "Subsystems/WorldSubsystem.h"
#include "GHWildlife.generated.h"

class AGHWildBeast;
class AGHHomeScene;
class AGHPlanetCharacter;

// 一颗共享星球只运行一份种群模拟。切换场景时撤销旧计时器和复制实体。
UCLASS()
class UGHWildlife final : public UWorldSubsystem
{
    GENERATED_BODY()
public:
    virtual void OnWorldBeginPlay(UWorld& World) override;

private:
    friend class FGHWildFightTest;
    friend class FGHWildTacticTest;
    friend class FGHSurfacePathTest;
    friend class FGHFieldHuntTest;
    friend class FGHPackHuntTest;
    friend class FGHDebugWorldTest;
    static constexpr int32 MaxRouteNodes = GH::AI::FPathQuery::MaxNodes;
    static constexpr double StepSeconds = .1;
    struct FWalker
    {
        TWeakObjectPtr<AGHWildBeast> Beast;
        FGHFieldHunt::FEncounter Encounter;
        bool bInPack = false;
        TOptional<GH::AI::FAttackPermit> Permit;
        FVector Home = FVector::ZeroVector;
        double RetryAt = 0.;
        double FallSpeed = 0.;
        int32 LostSteps = 0;
        int32 Steps = 0;
        double Speed = 0.;
        double Turn = 0.;
        TOptional<EGHWildChoice> Choice;
        double CommitUntil = 0.;
        GH::AI::FWildNavigation Navigation;

        void ClearChoice()
        {
            Choice.Reset();
            CommitUntil = 0.;
        }

        void ResetPursuit()
        {
            LostSteps = 0;
            Navigation.Reset();
            ClearChoice();
        }

        // 只消费一次换人通知。主动撤退没有新目标，仍须保留撤退承诺。
        void SyncTarget()
        {
            if (!Beast->bNewTarget) return;
            Beast->bNewTarget = false;
            ResetPursuit();
        }
    };

    void Start();
    UFUNCTION()
    void Stop(AActor* DestroyedScene);
    void Advance();
    TArray<AGHPlanetCharacter*, TInlineAllocator<8>> LivingPlayers() const;
    FWalker* FindWalker(const AGHWildBeast& Beast);
    void OnDirectHit(AGHWildBeast& Beast, AGHPlanetCharacter& Player);
    void OnDefeated(AGHWildBeast& Beast, AGHPlanetCharacter& Killer);
    void CoordinatePack(double Now);
    void OnWindupEnded(AGHWildBeast& Beast);
    bool Place(FWalker& Walker, int32 Index, const APawn* Near);
    bool Clear(const FVector& Point, const AGHWildBeast* Self, double Spacing) const;
    void Walk(FWalker& Walker);
    TOptional<GH::AI::FSurfaceStep> ProbeMove(const GH::AI::FTraversalContext& Surface,
        const AGHWildBeast& Beast, const FVector& Forward, double TravelCm,
        GH::AI::ESurfaceUse Use = GH::AI::ESurfaceUse::Walk) const;
    bool AdvancePush(FWalker& Walker, double Now);
    int32 BeginRouteBudget();

    // 这些值只在本步内借用。决策只读 Observation，无法取得墙后玩家的位置。
    struct FStepContext
    {
        FWalker& Walker;
        AGHWildBeast& Beast;
        TConstArrayView<AGHPlanetCharacter*> Players;
        double Now;
        GH::Combat::FSightStats* Sight;
        FVector Here = FVector::ZeroVector;
        double FromHome = 0., Leash = 0., BiteRange = 0., LoseRange = 0.;
        bool bProvoked = false;
        GH::AI::FWildObservation Observation{};
        GH::AI::FNavEvent NavEvent{};

        void SetPosition(const FVector& Position)
        {
            Here = Position;
            FromHome = FVector::Distance(Here, Walker.Home);
        }

        bool InTerritory(const FVector& Point) const
        {
            return FromHome <= Leash && FVector::DistSquared(Walker.Home, Point) <= Leash * Leash;
        }

        AGHPlanetCharacter* FindVisible(double Range) const;
        TOptional<GH::AI::FSurfaceGoal> MakeGoal(const GH::AI::FWildIntent& Intent) const;
    };
    static AGHPlanetCharacter* ResolvePlayer(const GH::AI::FPlayerRef& Ref, const UWorld* World);
    void Simulate(FWalker& Walker, TConstArrayView<AGHPlanetCharacter*> Players);
    bool AdvanceBody(FStepContext& Frame);
    bool KeepTarget(FStepContext& Frame);
    bool AdvanceAttack(FStepContext& Frame);
    void Observe(FStepContext& Frame) const;
    TOptional<EGHWildChoice> SelectTactic(FStepContext& Frame);
    GH::AI::EStep ExecuteWild(FStepContext& Frame, const GH::AI::FWildIntent& Intent);
    struct FDirectChoice
    {
        GH::AI::FSurfaceStep Step;
        bool bStrong; // 到达或显著推进，可结束排队和退避
    };
    TOptional<FDirectChoice> ChooseDirectStep(const FStepContext& Frame,
        const GH::AI::FSurfaceGoal& Goal, double StrideCm) const;
    GH::AI::EStep Navigate(FStepContext& Frame, const GH::AI::FWildIntent& Intent, double StrideCm);
    GH::AI::EPathReject CheckRoute(const FStepContext& Frame, const GH::AI::FSurfaceGoal& Goal) const;
    GH::AI::EStep FollowRoute(FStepContext& Frame, GH::AI::FSurfaceGoal Goal, double StrideCm, bool bJustPlanned = false);
    GH::AI::EStep CommitMove(FStepContext& Frame, const GH::AI::FSurfaceStep& Step, const GH::AI::FSurfaceGoal& Goal);
    GH::AI::EStep RequestRoute(FStepContext& Frame, const GH::AI::FSurfaceGoal& Goal, double StrideCm);
    void ResolvePursuit(FStepContext& Frame, GH::AI::EWildOp Op, GH::AI::EStep Result);

    TWeakObjectPtr<AGHHomeScene> Scene;
    FTimerHandle Timer;
    FRandomStream Random;
    int32 FirstSpecies = 0;
    TArray<FWalker> Herd;
    FGHFieldHunt FieldHunt;
    GH::AI::FPackCoordinator Pack;
    double NextAssignment = 0.;
    int32 PackTerrainRevision = 0;
    int32 PackBuildingRevision = 0;
    uint64 SlotQueryId = 0;
    int32 RemainingRouteNodes = MaxRouteNodes;
    double Radius = 0.;
    bool bTrace = false;
    void TraceEvent(const AGHWildBeast& Beast, const TCHAR* Op, const TCHAR* Reason, const TCHAR* Result);
#if !UE_BUILD_SHIPPING
    int32 TraceNumber = 0;
    FString LastDecision;
    void WriteTrace(FString Line);
    void TraceDecision(const GH::AI::FWildIntent& Intent, GH::AI::EStep Result, const FStepContext& Frame);
#endif
#if WITH_DEV_AUTOMATION_TESTS
    void AdvanceCost();
    void OnCostPostFlush();
    void StopCost();
    void FailCost(const TCHAR* Reason);
    bool PrepareCostScene(TArray<AGHPlanetCharacter*, TInlineAllocator<8>>& Players);
    GH::AI::FWildCostRun CostRun;
    GH::AI::FWildCostStep* Cost = nullptr;
    bool bPeaceful = false;
    bool bFightTest = false;
    bool bArcheryTest = false;
    bool bFieldTargets = false;
    TWeakObjectPtr<AGHPlanetCharacter> PackTarget;
    int32 Warmup = 0;
#else
    static constexpr GH::AI::FWildCostStep* Cost = nullptr;
#endif
};
