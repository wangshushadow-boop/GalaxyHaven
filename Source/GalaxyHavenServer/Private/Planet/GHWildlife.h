#pragma once

#include "CoreMinimal.h"
#include "AI/GHPackCoordinator.h"
#include "AI/GHSurfaceMovement.h"
#include "AI/GHWildDistribution.h"
#include "AI/GHWildNavigation.h"
#include "AI/GHWildCost.h"
#include "Misc/TVariant.h"
#include "Rewards/GHFieldHunt.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "AI/GHWildCostRun.h"
#endif
#include "Subsystems/WorldSubsystem.h"
#include "GHWildlife.generated.h"

class AGHWildBeast;
class AGHHomeScene;
class UGHPlanetInstance;
class AGHPlanetCharacter;

namespace GH::AI
{
    enum class ESpawnReject : uint8 { Invalid, Support, Reserved, Water, Fixed, Crowd, Overlap, Pending };
    struct FSpawnPose { FVector CenterCm, Forward; };
    using FSpawnResult = TVariant<FSpawnPose, ESpawnReject>;
}

// 专服会话持有唯一种群，场景只持有当前活动的复制实体。
UCLASS()
class UGHWildlife final : public UWorldSubsystem
{
    GENERATED_BODY()
public:
    virtual void OnWorldBeginPlay(UWorld& World) override;

private:
    friend class FGHWildFightTest;
    friend class FGHWildPopulationTest;
    friend class FGHWildTacticTest;
    friend class FGHSurfacePathTest;
    friend class FGHFieldHuntTest;
    friend class FGHPackHuntTest;
    friend class FGHDebugWorldTest;
    static constexpr int32 MaxRouteNodes = GH::AI::FPathQuery::MaxNodes;
    static constexpr double StepSeconds = .1;
    struct FRest
    {
        TOptional<GH::AI::FSpawnPose> Pose;
        int32 Health = 0, LifeHealth = 0, Generation = 0;
        EGHWildPhase Phase = EGHWildPhase::Roam;
        double PhaseStart = 0., PhaseDuration = 0.;
        TOptional<double> HealAfter;
    };
    struct FWalker
    {
        // 天然巢位一旦分配，远离玩家时无需生成实体。休眠只保存同一生命，不能触发重生。
        int32 MonsterId = 0;
        int32 SiteId = INDEX_NONE;
        TOptional<FRest> Rest;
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

        bool NeedsSite(double Now) const { return SiteId == INDEX_NONE && !Beast.IsValid() && Now >= RetryAt; }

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
    void OnDefeated(AGHWildBeast& Beast, AGHPlanetCharacter& Killer, double DefeatTime);
    void CoordinatePack(double Now);
    void OnWindupEnded(AGHWildBeast& Beast);
    enum class ESpawnSite : uint8 { Natural, Fixture, Target };
    enum class EHomeStatus : uint8 { Valid, Rebind, Occupied, Exhausted, Invalid, Pending };
    bool IsCurrent(const AGHHomeScene* Expected) const;
    bool StartPopulation();
    void Sleep(FWalker& Walker);
    bool UpdateActivity(int32 Index, double Now);
    bool PrepareStep(const FWalker& Walker, TConstArrayView<AGHPlanetCharacter*> Players) const;
    void PrepareBatch(GH::AI::FPlacementBatch& Batch, double Now);
    bool ReserveSite(int32 Index, GH::AI::FPlacementBatch& Batch);
    void RetryHome(FWalker& Walker, EHomeStatus Status);
    void ReportPopulation(const GH::AI::FPlacementBatch& Batch) const;
    GH::AI::FSpawnResult ProbeSurface(FVector Up, FVector Heading, ESpawnSite Site) const;
    GH::AI::FSpawnResult CheckSpace(GH::AI::FSpawnResult Surface, const AGHWildBeast* Self) const;
    GH::AI::FSpawnResult ProbeSpawn(FVector Up, FVector Heading, const AGHWildBeast* Self,
        ESpawnSite Site = ESpawnSite::Natural) const;
    EHomeStatus InspectRest(const FRest& Rest) const;
    TOptional<GH::AI::FSpawnPose> FindHome(const FWalker& Walker, int32 Index, int32 Generation, EHomeStatus& Status) const;
    bool CommitBirth(int32 Index, int32 MonsterId, const GH::AI::FSpawnPose& Pose);
    bool TryRespawn(FWalker& Walker);
    bool CommitRespawn(AGHWildBeast& Beast, const GH::AI::FSpawnPose& Pose, bool bRebind);
    void BeginLife(FWalker& Walker);
    float PatrolSpeed() const;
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
    double HomeDetectionCm() const;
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

    // 种群绑定会话星球，场景可反复卸载。休眠记录不引用旧场景。
    TWeakObjectPtr<UGHPlanetInstance> Habitat;
    TWeakObjectPtr<AGHHomeScene> Scene;
    FTimerHandle Timer;
    FRandomStream Random;
    int32 FirstSpecies = 0;
    uint32 PlacementRound = 0;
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
    bool PlaceFixture(int32 Index, const AGHPlanetCharacter* Near);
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
