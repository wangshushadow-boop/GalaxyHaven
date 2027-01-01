#pragma once

#include "CoreMinimal.h"
#include "Combat/GHTrainingBeast.h"
#include "StateTreeConditionBase.h"
#include "StateTreeInstanceData.h"
#include "StateTreeSchema.h"
#include "StateTreeTaskBase.h"
#include "GHBeastAI.generated.h"

class UStateTree;

namespace GH::Combat
{
    inline constexpr TCHAR TrainingTree[] = TEXT("/Game/GalaxyHaven/AI/ST_TrainingBeast");
}

// 共享已编译的树，每只兽只持有自己的执行实例。客户端不创建实例。
UCLASS()
class GALAXYHAVENGAMEPLAY_API UGHBeastBrain : public UObject
{
    GENERATED_BODY()
public:
    UPROPERTY()
    TObjectPtr<UStateTree> Tree;
    UPROPERTY()
    FStateTreeInstanceData Data;
};

UCLASS(meta = (DisplayName = "训练兽"))
class GALAXYHAVENGAMEPLAY_API UGHBeastSchema : public UStateTreeSchema
{
    GENERATED_BODY()
public:
    virtual bool IsStructAllowed(const UScriptStruct* Type) const override;
#if WITH_EDITOR
    virtual bool AllowQueuedCompilation() const override { return false; }
#endif
};

USTRUCT()
struct GALAXYHAVENGAMEPLAY_API FGHBeastTaskData
{
    GENERATED_BODY()

    UPROPERTY(Transient)
    float Elapsed = 0.f;
    UPROPERTY(Transient)
    float ActiveDuration = 0.f;
};

USTRUCT(meta = (DisplayName = "训练兽阶段"))
struct GALAXYHAVENGAMEPLAY_API FGHBeastTask : public FStateTreeTaskBase
{
    GENERATED_BODY()

    using FInstanceDataType = FGHBeastTaskData;
    virtual const UStruct* GetInstanceDataType() const override { return FInstanceDataType::StaticStruct(); }
    virtual EStateTreeRunStatus EnterState(FStateTreeExecutionContext& Context,
        const FStateTreeTransitionResult& Transition) const override;
    virtual EStateTreeRunStatus Tick(FStateTreeExecutionContext& Context, float DeltaTime) const override;

    UPROPERTY(EditAnywhere, Category = "AI")
    EGHBeastPhase Phase = EGHBeastPhase::Idle;
};

UENUM()
enum class EGHBeastSignal : uint8 { Downed, Sighted, LostSight, Provoked, Disengaged, Escaped };

USTRUCT()
struct GALAXYHAVENGAMEPLAY_API FGHBeastConditionData
{
    GENERATED_BODY()

    UPROPERTY(EditAnywhere, Category = "AI")
    EGHBeastSignal Signal = EGHBeastSignal::Sighted;
};

USTRUCT(meta = (DisplayName = "训练兽感知"))
struct GALAXYHAVENGAMEPLAY_API FGHBeastCondition : public FStateTreeConditionBase
{
    GENERATED_BODY()

    using FInstanceDataType = FGHBeastConditionData;
    virtual const UStruct* GetInstanceDataType() const override { return FInstanceDataType::StaticStruct(); }
    virtual bool TestCondition(FStateTreeExecutionContext& Context) const override;
};
