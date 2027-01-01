#include "GHStateTreeAsset.h"

#include "HAL/FileManager.h"
#include "Misc/PackageName.h"
#include "StateTree.h"
#include "StateTreeCompilerManager.h"
#include "StateTreeEditorData.h"
#include "StateTreeEditorSchema.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"

UStateTree* GH::Editor::FindTree(const FString& PackageName)
{
    const FString File = FPackageName::LongPackageNameToFilename(PackageName, FPackageName::GetAssetPackageExtension());
    if (!IFileManager::Get().FileExists(*File)) return nullptr;
    UStateTree* Tree = LoadObject<UStateTree>(nullptr, *(PackageName + TEXT(".") + FPackageName::GetShortName(PackageName)));
    return Tree && Tree->GetOutermost()->GetName() == PackageName ? Tree : nullptr;
}

UStateTree* GH::Editor::CreateTree(const FString& PackageName)
{
    return NewObject<UStateTree>(CreatePackage(*PackageName), *FPackageName::GetShortName(PackageName),
        RF_Public | RF_Standalone);
}

UStateTreeEditorData* GH::Editor::ResetTree(UStateTree& Tree)
{
    auto* Data = NewObject<UStateTreeEditorData>(&Tree, NAME_None, RF_Transactional);
    Tree.EditorData = Data;
    Data->EditorSchema = NewObject<UStateTreeEditorSchema>(Data, NAME_None, RF_Transactional);
    return Data;
}

bool GH::Editor::CompileTree(UStateTree& Tree, const TCHAR* Label)
{
    if (UE::StateTree::Compiler::FCompilerManager::CompileSynchronously(&Tree) && Tree.IsReadyToRun())
        return true;
    UE_LOG(LogTemp, Error, TEXT("编译%s失败 %s"), Label, *Tree.GetOutermost()->GetName());
    return false;
}

bool GH::Editor::SaveTree(UStateTree& Tree, const TCHAR* Label)
{
    const FString PackageName = Tree.GetOutermost()->GetName();
    const FString File = FPackageName::LongPackageNameToFilename(PackageName, FPackageName::GetAssetPackageExtension());
    IFileManager::Get().MakeDirectory(*FPaths::GetPath(File), true);
    FSavePackageArgs Args;
    Args.TopLevelFlags = RF_Public | RF_Standalone;
    if (!UPackage::SavePackage(Tree.GetOutermost(), &Tree, *File, Args))
    {
        UE_LOG(LogTemp, Error, TEXT("保存%s失败 %s"), Label, *File);
        return false;
    }
    UE_LOG(LogTemp, Display, TEXT("已保存%s %s"), Label, *File);
    return true;
}
