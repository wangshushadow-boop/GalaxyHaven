#include "AI/GHBuildWildTreeCommandlet.h"

#if WITH_EDITOR
#include "AI/GHWildBrain.h"
#include "HAL/FileManager.h"
#include "Misc/PackageName.h"
#include "StateTree.h"
#include "StateTreeCompilerManager.h"
#include "StateTreeEditingSubsystem.h"
#include "StateTreeEditorData.h"
#include "StateTreeEditorSchema.h"
#include "StateTreeState.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"

bool GH::AI::PrepareWildTree(EWildTreeUpdate Update)
{
    const FString PackageName(WildTree);
    const FString AssetName = FPackageName::GetShortName(PackageName);
    const FString File = FPackageName::LongPackageNameToFilename(PackageName, FPackageName::GetAssetPackageExtension());
    UStateTree* Tree = nullptr;
    if (IFileManager::Get().FileExists(*File))
    {
        Tree = LoadObject<UStateTree>(nullptr, *(PackageName + TEXT(".") + AssetName));
        if (!Tree || Tree->GetOutermost()->GetName() != PackageName)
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
        Tree = NewObject<UStateTree>(CreatePackage(*PackageName), *AssetName, RF_Public | RF_Standalone);
    }

    auto* Data = NewObject<UStateTreeEditorData>(Tree, NAME_None, RF_Transactional);
    Tree->EditorData = Data;
    Data->Schema = NewObject<UGHWildSchema>(Data, NAME_None, RF_Transactional);
    Data->EditorSchema = NewObject<UStateTreeEditorSchema>(Data, NAME_None, RF_Transactional);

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

    if (!UE::StateTree::Compiler::FCompilerManager::CompileSynchronously(Tree) || !UGHWildBrain::Supports(Tree))
    {
        UE_LOG(LogTemp, Error, TEXT("编译野兽战术树失败 %s"), *PackageName);
        return false;
    }

    IFileManager::Get().MakeDirectory(*FPaths::GetPath(File), true);
    FSavePackageArgs Args;
    Args.TopLevelFlags = RF_Public | RF_Standalone;
    if (!UPackage::SavePackage(Tree->GetOutermost(), Tree, *File, Args))
    {
        UE_LOG(LogTemp, Error, TEXT("保存野兽战术树失败 %s"), *File);
        return false;
    }
    UE_LOG(LogTemp, Display, TEXT("已保存野兽战术树 %s"), *File);
    return true;
}
#endif

int32 UGHBuildWildTreeCommandlet::Main(const FString& Params)
{
#if WITH_EDITOR
    using namespace GH::AI;
    const auto Update = FParse::Param(*Params, TEXT("CheckOnly")) ? EWildTreeUpdate::CheckOnly :
        FParse::Param(*Params, TEXT("Rebuild")) ? EWildTreeUpdate::Rebuild : EWildTreeUpdate::CreateMissing;
    return PrepareWildTree(Update) ? 0 : 1;
#else
    return 1;
#endif
}
