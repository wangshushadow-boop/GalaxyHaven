#include "AI/GHWildBrain.h"
#include "StateTree.h"
#include "StateTreeExecutionContext.h"

bool UGHWildSchema::IsStructAllowed(const UScriptStruct* Type) const
{
    return Type == FGHWildAllowed::StaticStruct() || Type == FGHWildUtility::StaticStruct() ||
        Type == FGHWildChoiceTask::StaticStruct();
}

bool UGHWildBrain::Supports(const UStateTree* Candidate)
{
    if (!IsValid(Candidate) || !Candidate->IsReadyToRun() || !Cast<UGHWildSchema>(Candidate->GetSchema()))
        return false;
    const auto States = Candidate->GetStates();
    return !States.IsEmpty() && States[0].HasChildren() &&
        States[0].SelectionBehavior == EStateTreeStateSelectionBehavior::TrySelectChildrenWithHighestUtility;
}

bool UGHWildBrain::Initialize()
{
    const FString Path = FString(GH::AI::WildTree) + TEXT(".ST_WildTactic");
    Tree = LoadObject<UStateTree>(nullptr, *Path);
    if (Supports(Tree)) return true;
    Tree = nullptr;
    UE_LOG(LogTemp, Error, TEXT("野兽战术树缺失、未编译或模式不匹配 %s"), *Path);
    return false;
}

bool UGHWildBrain::Allows(EGHWildChoice Choice) const
{
    return (Choice == EGHWildChoice::Pursue && Input.bCanPursue) ||
        (Choice == EGHWildChoice::Withdraw && Input.bCanWithdraw);
}

TOptional<EGHWildChoice> UGHWildBrain::Choose(const FGHWildChoiceInput& In)
{
    Output.Reset();
    if (In.Brain != EGHMonsterBrain::CautiousHunter || !FMath::IsFinite(In.Health01) ||
        In.Health01 < 0.f || In.Health01 > 1.f || (!In.bCanPursue && !In.bCanWithdraw)) return {};
    if (!Supports(Tree))
    {
        UE_LOG(LogTemp, Error, TEXT("野兽战术树不可运行 %s"), GH::AI::WildTree);
        return {};
    }

    Input = In;
    FStateTreeExecutionContext Context(*this, *Tree, Data);
    const auto Status = Context.Start();
    // Start 返回整棵树的状态，叶任务的失败还需检查本次进入状态的结果。
    const auto Result = Output;
    const bool bSelected = Status == EStateTreeRunStatus::Running &&
        Context.GetLastTickStatus() == EStateTreeRunStatus::Running && Result.IsSet();
    Context.Stop();
    if (bSelected) return Result;
    UE_LOG(LogTemp, Error, TEXT("野兽战术树未产生唯一合法选择 %s"), GH::AI::WildTree);
    return {};
}

bool FGHWildAllowed::TestCondition(FStateTreeExecutionContext& Context) const
{
    const auto* Brain = CastChecked<UGHWildBrain>(NotNullGet(Context.GetOwner()));
    return Brain->Allows(Context.GetInstanceData(*this).Choice);
}

float FGHWildUtility::GetScore(FStateTreeExecutionContext& Context) const
{
    const auto* Brain = CastChecked<UGHWildBrain>(NotNullGet(Context.GetOwner()));
    const auto Choice = Context.GetInstanceData(*this).Choice;
    return Choice == EGHWildChoice::Pursue ? Brain->Input.Health01 : 1.f - Brain->Input.Health01;
}

EStateTreeRunStatus FGHWildChoiceTask::EnterState(FStateTreeExecutionContext& Context,
    const FStateTreeTransitionResult&) const
{
    auto* Brain = CastChecked<UGHWildBrain>(NotNullGet(Context.GetOwner()));
    const auto Choice = Context.GetInstanceData(*this).Choice;
    if (Brain->Output || !Brain->Allows(Choice)) return EStateTreeRunStatus::Failed;
    Brain->Output = Choice;
    return EStateTreeRunStatus::Running;
}
