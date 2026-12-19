#include "Combat/GHBuildTrainingTreeCommandlet.h"

#if WITH_EDITOR
#include "Combat/GHBeastAI.h"
#include "Misc/PackageName.h"
#include "StateTree.h"
#include "StateTreeCompilerManager.h"
#include "StateTreeEditorData.h"
#include "StateTreeEditorSchema.h"
#include "StateTreeState.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"
#endif

int32 UGHBuildTrainingTreeCommandlet::Main(const FString&)
{
#if WITH_EDITOR
    const FString PackageName(GH::Combat::TrainingTree);
    UPackage* Package = CreatePackage(*PackageName);
    auto* Tree = NewObject<UStateTree>(Package, *FPackageName::GetShortName(PackageName), RF_Public | RF_Standalone);
    auto* Data = NewObject<UStateTreeEditorData>(Tree, NAME_None, RF_Transactional);
    Tree->EditorData = Data;
    Data->Schema = NewObject<UGHBeastSchema>(Data, NAME_None, RF_Transactional);
    Data->EditorSchema = NewObject<UStateTreeEditorSchema>(Data, NAME_None, RF_Transactional);

    auto& Root = Data->AddSubTree(TEXT("TrainingBeast"));
    auto& Alive = Root.AddChildState(TEXT("Alive"));
    const auto Add = [](UStateTreeState& Parent, FName Name, EGHBeastPhase Phase, float Duration = 0.f)
        -> UStateTreeState&
    {
        auto& State = Parent.AddChildState(Name);
        auto& Task = State.AddTask<FGHBeastTask>().GetNode();
        Task.Phase = Phase;
        Task.Duration = Duration;
        return State;
    };
    auto& Idle = Add(Alive, TEXT("Idle"), EGHBeastPhase::Idle);
    auto& Alert = Add(Alive, TEXT("Alert"), EGHBeastPhase::Alert);
    auto& Windup = Add(Alive, TEXT("Windup"), EGHBeastPhase::Windup, .9f);
    auto& Strike = Add(Alive, TEXT("Strike"), EGHBeastPhase::Strike, .2f);
    auto& Recover = Add(Alive, TEXT("Recover"), EGHBeastPhase::Recover, 1.4f);
    auto& Down = Add(Root, TEXT("Down"), EGHBeastPhase::Down, 8.f);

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

    if (!UE::StateTree::Compiler::FCompilerManager::CompileSynchronously(Tree) || !Tree->IsReadyToRun())
    {
        UE_LOG(LogTemp, Error, TEXT("编译训练兽状态树失败 %s"), *PackageName);
        return 1;
    }

    const FString File = FPackageName::LongPackageNameToFilename(PackageName, FPackageName::GetAssetPackageExtension());
    IFileManager::Get().MakeDirectory(*FPaths::GetPath(File), true);
    FSavePackageArgs Args;
    Args.TopLevelFlags = RF_Public | RF_Standalone;
    if (!UPackage::SavePackage(Package, Tree, *File, Args)) return 1;
    UE_LOG(LogTemp, Display, TEXT("已保存训练兽状态树 %s"), *File);
    return 0;
#else
    return 1;
#endif
}
