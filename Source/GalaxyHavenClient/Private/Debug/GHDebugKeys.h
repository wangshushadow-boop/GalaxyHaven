#pragma once

#include "Framework/Commands/InputChord.h"

class FConfigFile;

// 同一实例的开窗键在工具关闭时仍可用。其余两个快捷键只在面板已打开时生效。
struct FGHDebugKeys
{
    FInputChord Values[3]{EKeys::F10,EKeys::F6,EKeys::F7};
    bool bCapturing = false;
    bool Bind(int32 Index, const FInputChord& Chord);
    void Load(const FConfigFile& Layout);
    void Save(FConfigFile& Layout) const;
};
