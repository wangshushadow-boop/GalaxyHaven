#pragma once

#include "Subsystems/WorldSubsystem.h"
#include "GHBeastView.generated.h"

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
    struct FModel
    {
        TWeakObjectPtr<AGHTrainingBeast> Beast;
        TWeakObjectPtr<AGHWildBeast> Wild;
        TWeakObjectPtr<USceneComponent> Pivot;
        TWeakObjectPtr<UDynamicMeshComponent> Legs[4];
        double Gait = 0.;
        int32 LastHealth = 0;
        double BiteStart = -100.;
        bool bWindingUp = false;
        TWeakObjectPtr<UDynamicMeshComponent> Body;
        TWeakObjectPtr<UDynamicMeshComponent> Head;
        TWeakObjectPtr<UDynamicMeshComponent> Pulse;
        TWeakObjectPtr<UDynamicMeshComponent> Warning;
        FVector Player = FVector::ZeroVector;
        double LastStrike = -100.;
        bool bCounterattack = false;
    };
    TArray<FModel> Models;
    void Attach(AGHTrainingBeast& Beast);
    void AttachWild(AGHWildBeast& Beast);
    void Build(FModel& Model, AActor& Beast, USceneComponent* Parent);
    void AnimateWild(FModel& Model, float DeltaTime);
    void OnStrike(FVector PlayerPosition, bool bCounterattack, TWeakObjectPtr<AGHTrainingBeast> Beast);
};
