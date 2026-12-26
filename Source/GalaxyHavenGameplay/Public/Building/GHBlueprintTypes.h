#pragma once

#include "Building/GHConstruction.h"

namespace GH::Building
{
    class FBuildingGrid;

    // 编码体量和解码后的工作集分别计费。引用和展开路径均为全图共享预算。
    inline constexpr int32 MaxDesignBytes = 4 * 1024 * 1024;
    inline constexpr int32 MaxDesignParts = 32 * 1024 * 1024 / sizeof(FPiece);
    inline constexpr int32 MaxDesignGroups = MaxDesignBytes / (2 * sizeof(int32));
    inline constexpr int32 MaxPathEntries = MaxDesignBytes / sizeof(int32);
    inline constexpr int32 MaxSupportEntries = MaxDesignBytes / sizeof(int32);

    // 0 是隐式根，其他组按数组下标加一编号。每个零件只归属于一个直接父组。
    struct FAssemblyGroup
    {
        int32 Parent = 0;
        TArray<int32> Members;
        bool operator==(const FAssemblyGroup&) const = default;
    };

    // 各件位姿相对选择的局部基准，设计内编号从 1 连续分配。
    struct FBlueprintDesign
    {
        bool CanPlace() const
        {
            return !Parts.IsEmpty() && !Parts.ContainsByPredicate([](const FPiece& P)
                { return P.Kind != EPart::Module; });
        }
        TArray<FPiece> Parts;
        TArray<FAssemblyGroup> Groups;
    };

    GALAXYHAVENGAMEPLAY_API EPlacement CaptureBlueprint(const TArray<FPiece>& WorldParts,
        const TArray<int32>& Ids, int32 BaseId, FBlueprintDesign& Out, TArray<FPiece>& Built);
    GALAXYHAVENGAMEPLAY_API EPlacement ValidateBlueprint(const FBlueprintDesign& Design);
    GALAXYHAVENGAMEPLAY_API EPlacement PlanBlueprint(const UWorld& World, const TArray<FPiece>& Parts,
        const FBlueprintDesign& Design, const FPiece& Anchor, FConstructionPlan& Out,
        const FBuildingGrid* Grid = nullptr);
    GALAXYHAVENGAMEPLAY_API bool EncodeBlueprint(const FBlueprintDesign& Design, TArray<uint8>& Data);
    GALAXYHAVENGAMEPLAY_API bool DecodeBlueprint(const TArray<uint8>& Data, FBlueprintDesign& Design);
}
