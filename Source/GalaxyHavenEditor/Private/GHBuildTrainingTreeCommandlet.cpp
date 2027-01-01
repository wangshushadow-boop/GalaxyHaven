#include "GHBuildTrainingTreeCommandlet.h"

#include "Combat/GHBeastAI.h"
#include "GHStateTreeAsset.h"
#include "StateTree.h"
#include "StateTreeEditorData.h"
#include "StateTreeState.h"

int32 UGHBuildTrainingTreeCommandlet::Main(const FString&)
{
    const FString PackageName(GH::Combat::TrainingTree);
    UStateTree* Tree = GH::Editor::CreateTree(PackageName);
    auto* Data = GH::Editor::ResetTree(*Tree);
    Data->Schema = NewObject<UGHBeastSchema>(Data, NAME_None, RF_Transactional);

    auto& Root = Data->AddSubTree(TEXT("TrainingBeast"));
    auto& Alive = Root.AddChildState(TEXT("Alive"));
    const auto Add = [](UStateTreeState& Parent, FName Name, EGHBeastPhase Phase)
        -> UStateTreeState&
    {
        auto& State = Parent.AddChildState(Name);
        auto& Task = State.AddTask<FGHBeastTask>().GetNode();
        Task.Phase = Phase;
        return State;
    };
    auto& Idle = Add(Alive, TEXT("Idle"), EGHBeastPhase::Idle);
    auto& Alert = Add(Alive, TEXT("Alert"), EGHBeastPhase::Alert);
    auto& Windup = Add(Alive, TEXT("Windup"), EGHBeastPhase::Windup);
    auto& Strike = Add(Alive, TEXT("Strike"), EGHBeastPhase::Strike);
    auto& Recover = Add(Alive, TEXT("Recover"), EGHBeastPhase::Recover);
    auto& Down = Add(Root, TEXT("Down"), EGHBeastPhase::Down);

    const auto When = [](UStateTreeState& From, EGHBeastSignal Signal, UStateTreeState& To)
    {
        auto& Link = From.AddTransition(EStateTreeTransitionTrigger::OnTick, EStateTreeTransitionType::GotoState, &To);
        Link.AddConditionWithOuter<FGHBeastCondition>(&From).GetInstanceData().Signal = Signal;
        Link.Priority = Signal == EGHBeastSignal::Downed
            ? EStateTreeTransitionPriority::Critical : EStateTreeTransitionPriority::High;
    };
    const auto After = [](UStateTreeState& From, UStateTreeState& To)
    {
        From.AddTransition(EStateTreeTransitionTrigger::OnStateSucceeded, EStateTreeTransitionType::GotoState, &To);
    };
    When(Alive, EGHBeastSignal::Downed, Down);
    When(Idle, EGHBeastSignal::Sighted, Alert);
    When(Alert, EGHBeastSignal::LostSight, Idle);
    When(Alert, EGHBeastSignal::Provoked, Windup);
    When(Windup, EGHBeastSignal::Escaped, Idle);
    After(Windup, Strike);
    After(Strike, Recover);
    When(Recover, EGHBeastSignal::Disengaged, Idle);
    After(Recover, Windup);
    After(Down, Idle);

    return GH::Editor::CompileTree(*Tree, TEXT("训练兽状态树")) &&
        GH::Editor::SaveTree(*Tree, TEXT("训练兽状态树")) ? 0 : 1;
}
