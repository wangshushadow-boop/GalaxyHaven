#pragma once

#include "Building/GHConstruction.h"
#include "Building/GHAssemblySocket.h"
#include "Inventory/GHMaterials.h"

struct FGHWallCatalog;

namespace GH::Building
{
    // 编码体量和解码后的工作集分别计费。引用和展开路径均为全图共享预算。
    inline constexpr int32 MaxDesignBytes = 4 * 1024 * 1024;
    inline constexpr int32 MaxDesignParts = 32 * 1024 * 1024 / sizeof(FPiece);
    inline constexpr int32 MaxDesignGroups = MaxDesignBytes / (2 * sizeof(int32));
    inline constexpr int32 MaxDesignSockets = MaxDesignBytes / (6 * sizeof(int32));
    inline constexpr int32 MaxPathEntries = MaxDesignBytes / sizeof(int32);
    inline constexpr int32 MaxSupportEntries = MaxDesignBytes / sizeof(int32);

    // 0 是隐式根，其他组按数组下标加一编号。每个零件只归属于一个直接父组。
    struct FAssemblyGroup
    {
        int32 Parent = 0;
        TArray<int32> Members;
        bool operator==(const FAssemblyGroup&) const = default;
    };

    // 无根设计用本地 FloorId=0 标识外接要求，根设计的模板基准地基位于局部原点。局部编号从 1 连续分配，地基坐标为 400 cm 整数倍。
    struct FBlueprintDesign
    {
        TArray<FPiece> Parts;
        TArray<FAssemblyGroup> Groups;
        TArray<FAssemblySocket> Sockets;
    };

    // 数组顺序与设计一致。已建成员保留现场身份，尚未确认的分区用负的成员序号引用。
    struct FBuildSite
    {
        FGuid Id;
        int32 Revision = 1;
        TArray<FPiece> Built;
        // 桥板的近端由柱位隐式决定。补建时必须仍是原先的柱，防止新柱冒领。
        TMap<int32,int32> BridgeSeats;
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
        const TArray<int32>& Ids, int32 BaseId, FBlueprintDesign& Out, TArray<FPiece>& Built, int32* PrimaryId = nullptr);
    GALAXYHAVENGAMEPLAY_API EPlacement ValidateBlueprint(const FBlueprintDesign& Design);
    // Anchor 是已选位地基。吸附时用 Quarters 旋转内部布局。原址模式只读取 Site。
    GALAXYHAVENGAMEPLAY_API EPlacement PlanBlueprint(const UWorld& World, const FGHWallCatalog& Walls, const TArray<FPiece>& Parts,
        const FBlueprintDesign& Design, const FPiece& Anchor, int32 Quarters, bool bMirror,
        const FBuildSite* Site, FConstructionPlan& Out, TFunction<bool(const FPiece&)> Accessible = {});
    GALAXYHAVENGAMEPLAY_API bool EncodeBlueprint(const FBlueprintDesign& Design, TArray<uint8>& Data);
    GALAXYHAVENGAMEPLAY_API bool DecodeBlueprint(const TArray<uint8>& Data, FBlueprintDesign& Design);
}
