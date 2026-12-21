#pragma once

#include "Building/GHConstruction.h"
#include "Inventory/GHMaterials.h"

struct FGHWallCatalog;

namespace GH::Building
{
    inline constexpr int32 MaxDesignParts = 512;
    inline constexpr int32 MaxDesignBytes = 128 * 1024;

    // 无根设计用本地 FloorId=0 标识外接要求，根设计的模板基准地基位于局部原点。局部编号从 1 连续分配，地基坐标为 400 cm 整数倍。
    struct FBlueprintDesign
    {
        TArray<FPiece> Parts;
    };

    // 数组顺序与设计一致。已建成员保留现场身份，尚未确认的分区用负的成员序号引用。
    struct FBuildSite
    {
        FGuid Id;
        int32 Revision = 1;
        TArray<FPiece> Built;
    };

    // 一次成功施工可能影响多个已授权的原址。整批先序列化，正式施工失败时直接释放。
    struct FSiteUpdate
    {
        FBuildSite Site;
        TArray<uint8> Bytes;
    };

    // 预设与玩家快照共用局部引用、计价和正式施工验证。
    GALAXYHAVENGAMEPLAY_API FBlueprintDesign BlueprintPreset(int32 Index);
    GALAXYHAVENGAMEPLAY_API EPlacement CaptureBlueprint(const TArray<FPiece>& WorldParts,
        const TArray<int32>& Ids, int32 BaseId, FBlueprintDesign& Out, TArray<FPiece>& Built);
    GALAXYHAVENGAMEPLAY_API EPlacement ValidateBlueprint(const FBlueprintDesign& Design);
    // Anchor 是已选位地基。吸附时用 Quarters 旋转内部布局。原址模式只读取 Site。
    GALAXYHAVENGAMEPLAY_API EPlacement PlanBlueprint(const UWorld& World, const FGHWallCatalog& Walls, const TArray<FPiece>& Parts,
        const FBlueprintDesign& Design, const FPiece& Anchor, int32 Quarters, bool bMirror,
        const FBuildSite* Site, FConstructionPlan& Out, TFunction<bool(const FPiece&)> Accessible = {});
    GALAXYHAVENGAMEPLAY_API bool EncodeBlueprint(const FBlueprintDesign& Design, TArray<uint8>& Data);
    GALAXYHAVENGAMEPLAY_API bool DecodeBlueprint(const TArray<uint8>& Data, FBlueprintDesign& Design);
}
