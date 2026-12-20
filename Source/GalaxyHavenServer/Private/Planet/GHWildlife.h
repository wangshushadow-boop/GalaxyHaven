#pragma once

#include "CoreMinimal.h"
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
    friend class FGHDebugWorldTest;
    struct FWalker
    {
        TWeakObjectPtr<AGHWildBeast> Beast;
        FVector Home = FVector::ZeroVector;
        double RetryAt = 0.;
        double FallSpeed = 0.;
        int32 LostSteps = 0;
        int32 Steps = 0;
        double Speed = 0.;
        double Turn = 0.;
    };

    void Start();
    UFUNCTION()
    void Stop(AActor* DestroyedScene);
    void Advance();
    void OnDefeated(AGHWildBeast& Beast, AGHPlanetCharacter& Killer);
    bool Place(FWalker& Walker, int32 Index, const APawn* Near);
    bool Clear(const FVector& Point, const AGHWildBeast* Self, double Spacing) const;
    void Walk(FWalker& Walker);
    bool Step(FWalker& Walker, FVector Forward, double Stride, bool bPush = false);
    bool AdvancePush(FWalker& Walker, double Now);
    bool Approach(FWalker& Walker, FVector Goal, double Stride);
    void Simulate(FWalker& Walker, TConstArrayView<AGHPlanetCharacter*> Players);

    TWeakObjectPtr<AGHHomeScene> Scene;
    FTimerHandle Timer;
    FRandomStream Random;
    int32 FirstSpecies = 0;
    int32 DefeatSerial = 0;
    uint64 LootSeed = 0;
    TArray<FWalker> Herd;
    double Radius = 0.;
    bool bTrace = false;
#if WITH_DEV_AUTOMATION_TESTS
    bool bPeaceful = false;
    bool bFightTest = false;
    bool bArcheryTest = false;
    int32 Warmup = 0;
#endif
};
