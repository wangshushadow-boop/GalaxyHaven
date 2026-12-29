#pragma once

#include "Subsystems/WorldSubsystem.h"
#include "GHBeastView.generated.h"

struct FGHTargetReaction;
class AGHTrainingBeast;
class AGHWildBeast;
class UDynamicMeshComponent;
class USceneComponent;

UCLASS()
class UGHBeastView final : public UTickableWorldSubsystem
{
    GENERATED_BODY()

public:
    virtual void Initialize(FSubsystemCollectionBase& Collection) override;
    virtual void Deinitialize() override;
    virtual void Tick(float DeltaTime) override;
    virtual bool IsTickable() const override { return !Models.IsEmpty(); }
    virtual TStatId GetStatId() const override;

private:
    void React(AActor& Actor, const FGHTargetReaction& Hit);
    struct FModel
    {
        TWeakObjectPtr<AGHTrainingBeast> Beast;
        TWeakObjectPtr<AGHWildBeast> Wild;
        TWeakObjectPtr<USceneComponent> Pivot;
        TWeakObjectPtr<UDynamicMeshComponent> Legs[4];
        double Gait = 0.;
        int32 Encounter = 0;
        FVector Away = FVector::ZeroVector;
        float Angle = 0, Lift = 0, Hold = 0, Duration = 0;
        bool bRanged = false;
        double Start = 0;
        double Reaction(double Now, int32 Current, bool bDown, double& Height) const;
        double BiteStart = -100.;
        bool bWindingUp = false;
        TWeakObjectPtr<UDynamicMeshComponent> Body;
        TWeakObjectPtr<UDynamicMeshComponent> Head;
        TWeakObjectPtr<UDynamicMeshComponent> Warning;
        int32 Volley = 0;
    };
    TArray<FModel> Models;
    void Attach(AGHTrainingBeast& Beast);
    void AttachWild(AGHWildBeast& Beast);
    void Build(FModel& Model, AActor& Beast, USceneComponent* Parent);
    void AnimateWild(FModel& Model, float DeltaTime);
};
