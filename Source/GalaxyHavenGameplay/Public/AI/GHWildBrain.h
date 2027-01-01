#pragma once

#include "CoreMinimal.h"
#include "Planet/GHWildTactic.h"
#include "StateTreeConditionBase.h"
#include "StateTreeConsiderationBase.h"
#include "StateTreeInstanceData.h"
#include "StateTreeSchema.h"
#include "StateTreeTaskBase.h"
#include "GHWildBrain.generated.h"

class UStateTree;

namespace GH::AI
{
    inline constexpr TCHAR WildTree[] = TEXT("/Game/GalaxyHaven/AI/ST_WildTactic");
}

// 每只野兽独立持有执行数据，树只在一次战术选择期间运行。
UCLASS()
class GALAXYHAVENGAMEPLAY_API UGHWildBrain final : public UObject
{
    GENERATED_BODY()
public:
    static bool Supports(const UStateTree* Candidate);
    bool Initialize();
    TOptional<EGHWildChoice> Choose(const FGHWildChoiceInput& In);

private:
    friend struct FGHWildAllowed;
    friend struct FGHWildUtility;
    friend struct FGHWildChoiceTask;

    bool Allows(EGHWildChoice Choice) const;
    UPROPERTY(Transient)
    TObjectPtr<UStateTree> Tree;
    UPROPERTY(Transient)
    FStateTreeInstanceData Data;
    FGHWildChoiceInput Input{};
    TOptional<EGHWildChoice> Output;
};

UCLASS(meta = (DisplayName = "野兽战术"))
class GALAXYHAVENGAMEPLAY_API UGHWildSchema final : public UStateTreeSchema
{
    GENERATED_BODY()
public:
    virtual bool IsStructAllowed(const UScriptStruct* Type) const override;
#if WITH_EDITOR
    virtual bool AllowQueuedCompilation() const override { return false; }
#endif
};

// 条件、评分和任务只读取分支配置。生命比例、行动资格和结果都留在本次选择的 Owner 上。
USTRUCT()
struct GALAXYHAVENGAMEPLAY_API FGHWildBranchData
{
    GENERATED_BODY()
    UPROPERTY(EditAnywhere, Category = "AI")
    EGHWildChoice Choice = EGHWildChoice::Pursue;
};

USTRUCT(meta = (DisplayName = "战术可用"))
struct GALAXYHAVENGAMEPLAY_API FGHWildAllowed : public FStateTreeConditionBase
{
    GENERATED_BODY()
    using FInstanceDataType = FGHWildBranchData;
    virtual const UStruct* GetInstanceDataType() const override { return FInstanceDataType::StaticStruct(); }
    virtual bool TestCondition(FStateTreeExecutionContext& Context) const override;
};

USTRUCT(meta = (DisplayName = "按生命比例评分"))
struct GALAXYHAVENGAMEPLAY_API FGHWildUtility : public FStateTreeConsiderationBase
{
    GENERATED_BODY()
    using FInstanceDataType = FGHWildBranchData;
    virtual const UStruct* GetInstanceDataType() const override { return FInstanceDataType::StaticStruct(); }
    virtual float GetScore(FStateTreeExecutionContext& Context) const override;
};

USTRUCT(meta = (DisplayName = "输出野兽战术"))
struct GALAXYHAVENGAMEPLAY_API FGHWildChoiceTask : public FStateTreeTaskBase
{
    GENERATED_BODY()
    FGHWildChoiceTask() { bShouldCallTick = false; }
    using FInstanceDataType = FGHWildBranchData;
    virtual const UStruct* GetInstanceDataType() const override { return FInstanceDataType::StaticStruct(); }
    virtual EStateTreeRunStatus EnterState(FStateTreeExecutionContext& Context,
        const FStateTreeTransitionResult& Transition) const override;
};
