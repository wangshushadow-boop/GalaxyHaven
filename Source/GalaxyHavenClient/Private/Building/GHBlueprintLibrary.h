#pragma once

#include "Building/GHBlueprintTypes.h"

namespace GH::Building
{
    struct FBlueprintEntry
    {
        FGuid Id;
        FString Name;
        int32 Revision = 0;
        uint32 Digest = 0;
        FBlueprintDesign Design;
        FString Error;

        FBlueprintEntry OverwriteTarget() const { return {Id,Name,Revision,Digest,{},Error}; }
    };

    // 名称仅用于展示。档位和条目路径均由本机生成，不经网络传输。
    class FBlueprintLibrary
    {
    public:
        FBlueprintLibrary();
        explicit FBlueprintLibrary(const FString& Profile);
        TArray<FBlueprintEntry> List() const;
        bool Read(FGuid Id, int32 Revision, uint32 Digest, FBlueprintEntry& Entry) const;
        // 空 Entry 创建新副本，已有 Entry 必须匹配磁盘版本。失败不改调用方草稿。
        bool Save(FBlueprintEntry& Entry, const FString& Name, const FBlueprintDesign& Design, FString& Error) const;
        bool Remove(const FBlueprintEntry& Entry, FString& Error) const;

    private:
        FString Directory;
        FString File(FGuid Id) const;
        bool Matches(const FBlueprintEntry& Entry, TArray<uint8>* Previous = nullptr) const;
    };
}
