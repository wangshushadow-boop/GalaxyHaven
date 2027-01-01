#pragma once

#include "Interaction/GHSite.h"
#include "Building/GHConstruction.h"

namespace GH::Building
{
    class FBuildingGrid;
    struct FPendingParts;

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
        // 本地库允许保存大型设计。登记施工时双端按实际碰撞盒数核对同一笔预算。
        bool FitsConstruction() const
        {
            if (Parts.Num() > Construction::MaxPieces) return false;
            int32 Remaining = Construction::MaxPieces;
            for (const auto& P : Parts)
            {
                Remaining -= P.BoxCount();
                if (Remaining < 0) return false;
            }
            return true;
        }
        TArray<FPiece> Parts;
        TArray<FAssemblyGroup> Groups;
    };

    namespace Blueprint
    {
        struct FLayout;

        // 只在本次施工期间借用设计。对齐后的成员和拖建偏移不写回原稿。
        struct FPlacement
        {
            const FBlueprintDesign& Design;
            TConstArrayView<FPiece> Fitted;
            FLayout* const Layout;
            const GH::Interaction::FSiteArea* Area = nullptr; // 现场施工由角色提供，离线编辑不访问区块。
            FVector Shift = FVector::ZeroVector;
            bool bMirror = false;

            FPlacement(const FBlueprintDesign& Source) : Design(Source), Layout(nullptr) {}
            explicit FPlacement(FLayout& Prepared);
        };
    }

    // 可选的现场下标按设计编号排列，现场数组变更后不可复用。
    GALAXYHAVENGAMEPLAY_API EPlacement CaptureBlueprint(const TArray<FPiece>& WorldParts,
        TConstArrayView<int32> Ids, int32 BaseId, FBlueprintDesign& Out, TArray<int32>* OutIndices = nullptr,
        const FBuildingGrid* Grid = nullptr);
    GALAXYHAVENGAMEPLAY_API EPlacement ValidateBlueprint(const FBlueprintDesign& Design);
    // 单组只检查位置和结构。通过后再整组选料并计费。
    GALAXYHAVENGAMEPLAY_API EPlacement PlanBlueprint(const UWorld& World, const TArray<FPiece>& Parts,
        const Blueprint::FPlacement& Placement, const FPiece& Anchor, FConstructionPlan& Out,
        const FBuildingGrid* Grid = nullptr, const FPendingParts* Accepted = nullptr, bool bCommit = false);
    // 登记时可接收本次编码的纯几何副本，作为本地预览缓存。
    GALAXYHAVENGAMEPLAY_API bool EncodeBlueprint(const FBlueprintDesign& Design, TArray<uint8>& Data,
        FBlueprintDesign* OutLayout = nullptr);
    GALAXYHAVENGAMEPLAY_API bool DecodeBlueprint(TConstArrayView<uint8> Data, FBlueprintDesign& Design);
}
