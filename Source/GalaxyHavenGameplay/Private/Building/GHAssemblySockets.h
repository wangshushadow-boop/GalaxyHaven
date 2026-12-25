#pragma once

#include "Building/GHBlueprintTypes.h"

namespace GH::Building::Blueprint
{
    // 确定主基准，归一化无根成员，暂存仍以现场编号标识的外接要求。
    EPlacement CaptureMounts(TConstArrayView<FPiece> World, int32 BaseId, FBlueprintDesign& Draft, int32& PrimaryId);
    void RemapMounts(FBlueprintDesign& Design, const TMap<int32,int32>& MemberIds);

    // 输入顺序优先，再按安装依赖排序。采集时允许有不在选区内的外部承载件。
    bool OrderDependencies(TArray<FPiece>& Parts, bool bAllowExternal);

    struct FMount
    {
        const FAssemblySocket* Main = nullptr;
        const FAssemblySocket* Link = nullptr;
        TArray<const FAssemblySocket*> Extra;
    };

    // 按成员建立外接索引。没有外接表的单宿主设计只需一个隐式主端。
    bool IndexMounts(const FBlueprintDesign& Design, TArray<FMount>& Mounts);

    struct FMountTargets
    {
        TArray<FMount> Mounts;
        TArray<const FPiece*> Ports;
        EPlacement Match(TConstArrayView<FPiece> World, const FBlueprintDesign& Design,
            const FPiece& Anchor, int32 Quarters, bool bMirror);
        EPlacement Connect(const FPiece& Local, const FPiece& Anchor, int32 Quarters, bool bMirror,
            TConstArrayView<FPiece> Previous, FPiece& Out) const;
    };
}
