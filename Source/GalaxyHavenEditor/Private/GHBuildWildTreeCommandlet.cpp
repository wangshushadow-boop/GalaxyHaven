#include "GHBuildWildTreeCommandlet.h"

#include "AI/GHWildBrain.h"
#include "GHStateTreeAsset.h"
#include "HAL/FileManager.h"
#include "Misc/PackageName.h"
#include "StateTree.h"
#include "StateTreeEditorData.h"
#include "StateTreeEditingSubsystem.h"
#include "StateTreeState.h"

bool GH::AI::PrepareWildTree(EWildTreeUpdate Update)
{
    const FString PackageName(WildTree);
    const FString File = FPackageName::LongPackageNameToFilename(PackageName, FPackageName::GetAssetPackageExtension());
    UStateTree* Tree = nullptr;
    if (IFileManager::Get().FileExists(*File))
    {
        Tree = GH::Editor::FindTree(PackageName);
        if (!Tree)
        {
            UE_LOG(LogTemp, Error, TEXT("无法读取原路径上的野兽战术树，未覆盖 %s"), *File);
            return false;
        }
        if (Update != EWildTreeUpdate::Rebuild)
        {
            if (Cast<UStateTreeEditorData>(Tree->EditorData) &&
                !UStateTreeEditingSubsystem::NeedsRecompile(Tree) && UGHWildBrain::Supports(Tree))
                return true;
            UE_LOG(LogTemp, Error, TEXT("野兽战术树不可用或需要重新编译，未覆盖 %s。请在编辑器修复，或用 -run=GHBuildWildTree -Rebuild 重建"), *File);
            return false;
        }
    }
    else
    {
        if (Update == EWildTreeUpdate::CheckOnly)
        {
            UE_LOG(LogTemp, Error, TEXT("缺少野兽战术树 %s，请执行 workspace.py data 生成"), *File);
            return false;
        }
        Tree = GH::Editor::CreateTree(PackageName);
    }

    auto* Data = GH::Editor::ResetTree(*Tree);
    Data->Schema = NewObject<UGHWildSchema>(Data, NAME_None, RF_Transactional);
    auto& Root = Data->AddSubTree(TEXT("WildTactic"));
    Root.SelectionBehavior = EStateTreeStateSelectionBehavior::TrySelectChildrenWithHighestUtility;
    const auto AddBranch = [&Root](FName Name, EGHWildChoice Choice)
    {
        auto& Leaf = Root.AddChildState(Name);
        Leaf.AddEnterCondition<FGHWildAllowed>().GetInstanceData().Choice = Choice;
        Leaf.AddConsideration<FGHWildUtility>().GetInstanceData().Choice = Choice;
        Leaf.AddTask<FGHWildChoiceTask>().GetInstanceData().Choice = Choice;
    };
    // 同分按子状态顺序选择。资格由进入条件决定，零分仍可成为唯一合法选项。
    AddBranch(TEXT("Pursue"), EGHWildChoice::Pursue);
    AddBranch(TEXT("Withdraw"), EGHWildChoice::Withdraw);

    return GH::Editor::CompileTree(*Tree, TEXT("野兽战术树")) && UGHWildBrain::Supports(Tree) &&
        GH::Editor::SaveTree(*Tree, TEXT("野兽战术树"));
}

int32 UGHBuildWildTreeCommandlet::Main(const FString& Params)
{
    using namespace GH::AI;
    const auto Update = FParse::Param(*Params, TEXT("CheckOnly")) ? EWildTreeUpdate::CheckOnly :
        FParse::Param(*Params, TEXT("Rebuild")) ? EWildTreeUpdate::Rebuild : EWildTreeUpdate::CreateMissing;
    return PrepareWildTree(Update) ? 0 : 1;
}
