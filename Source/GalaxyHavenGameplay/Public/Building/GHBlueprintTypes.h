#pragma once

#include "Building/GHBuildRequest.h"

namespace GH::Building
{
    // 模板基准地基位于局部原点。局部编号从 1 连续分配，地基坐标为 400 cm 整数倍。
    struct FBlueprintDesign
    {
        TArray<FPiece> Parts;
    };

    // 保留每个成员建成时的几何与实例身份，数组顺序与设计一致。
    struct FBuildSite
    {
        FGuid Id;
        int32 Revision = 1;
        TArray<FPiece> Built;
    };

    struct FBlueprintPlan
    {
        TArray<FPiece> Built;
        TArray<FPiece> Added;
        int32 Stone = 0;
        int32 Problem = 0; // 有问题的局部编号
    };

    // 0 为双柱平台，1 为两层前哨。
    GALAXYHAVENGAMEPLAY_API FBlueprintDesign BlueprintPreset(int32 Index);
    GALAXYHAVENGAMEPLAY_API EPlacement CaptureBlueprint(const TArray<FPiece>& WorldParts,
        const TArray<int32>& Ids, int32 BaseId, FBlueprintDesign& Out, TArray<FPiece>& Built);
    GALAXYHAVENGAMEPLAY_API EPlacement ValidateBlueprint(const FBlueprintDesign& Design);
    // Anchor 是已选位地基。吸附时用 Quarters 旋转内部布局。原址模式只读取 Site。
    GALAXYHAVENGAMEPLAY_API EPlacement PlanBlueprint(const UWorld& World, const TArray<FPiece>& Parts,
        const FBlueprintDesign& Design, const FPiece& Anchor, int32 Quarters, bool bMirror,
        const FBuildSite* Site, FBlueprintPlan& Out);
    GALAXYHAVENGAMEPLAY_API bool EncodeBlueprint(const FBlueprintDesign& Design, TArray<uint8>& Data);
    GALAXYHAVENGAMEPLAY_API bool DecodeBlueprint(const TArray<uint8>& Data, FBlueprintDesign& Design);
}
