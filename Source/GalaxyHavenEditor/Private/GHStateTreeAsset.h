#pragma once

#include "CoreMinimal.h"

class UStateTree;
class UStateTreeEditorData;

namespace GH::Editor
{
    UStateTree* FindTree(const FString& PackageName);
    UStateTree* CreateTree(const FString& PackageName);
    UStateTreeEditorData* ResetTree(UStateTree& Tree);
    bool CompileTree(UStateTree& Tree, const TCHAR* Label);
    bool SaveTree(UStateTree& Tree, const TCHAR* Label);
}
