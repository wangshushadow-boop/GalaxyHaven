#pragma once

#include "Debug/GHDebug.h"

namespace GH::Debug::Presets
{
    using FGroups = TArray<FGHDebugBatch>;

    // 键与作用域使用稳定名称，运行时编号和会话凭据不进入文件。
    FString Encode(const UGHDebugTuning& Store, bool bWriter, const FString& Name);
    bool Decode(const FString& Json, UGHDebugTuning& Store, bool bWriter, FGroups& Out, FString& Error);
    bool Validate(const FGroups& Groups, UGHDebugTuning& Store, bool bWriter, FString& Error);
    FString Describe(const FGroups& Groups, const UGHDebugTuning& Store);
    FGHDebugBatch& GroupFor(FGroups& Groups, const UGHDebugTuning& Store, EGHParam Id);

    // 只接受 Presets 目录下的单个名称，窗口关闭即停止检查。
    class FFile
    {
    public:
        static FString Path(const FString& Name);
        bool Save(const FString& Name, const FString& Json, FString& Error);
        bool Read(const FString& Name, FString& Json, FString& Error);
        bool Poll(const FString& Name, FString& Json, FString& Error);
    private:
        FString Observed, LastText;
        FDateTime Modified;
        int64 Size = -1;
        bool bPending = false;
    };
}
