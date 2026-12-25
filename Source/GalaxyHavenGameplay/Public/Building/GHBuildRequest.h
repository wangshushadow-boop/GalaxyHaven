#pragma once

#include "CoreMinimal.h"
#include "Building/GHHomeBuilding.h"
#include "GHBuildRequest.generated.h"

UENUM()
enum class EGHBuildAction : uint8 { Place, Dismantle, Clear, Cut, Patch, Line, Fill, Erase, Blast, Winch, Reel, Release, Block, StrikeJoint, Reinforce, DoorFrame, Blueprint, Rebuild, MaterialSwap };

UENUM()
enum class EGHBuildRecipe : uint8 { Single, Line, Rectangle, Perimeter, Pair, Frame, Stairwell, Braced };

// 只描述射线、构件选择和预览所见。命中与槽号供复核，不能指定新构件的姿态和 ID。
USTRUCT()
struct FGHBuildRequest
{
    GENERATED_BODY()

    UPROPERTY()
    FVector Eye = FVector::ZeroVector;

    UPROPERTY()
    FVector Aim = FVector::ZeroVector;

    // 墙体编辑只提交同一视点的两条射线，由服务端重新求交和选格。
    UPROPERTY()
    FVector EndAim = FVector::ZeroVector;

    UPROPERTY()
    FVector Hit = FVector::ZeroVector;

    // 新地基的槽号总为零，另核对基准点，避免边界两侧选到不同方向。
    UPROPERTY()
    FVector ExpectedFloor = FVector::ZeroVector;

    UPROPERTY()
    uint8 Kind = 0;

    UPROPERTY()
    uint8 Turns = 0;

    UPROPERTY()
    int32 PreferredSlot = INDEX_NONE;

    UPROPERTY()
    int32 GuideId = 0;

    UPROPERTY()
    uint8 ExpectedRotation = 0;

    UPROPERTY()
    int32 Level = 0;

    UPROPERTY()
    uint8 Rotation = 0;

    UPROPERTY()
    int32 HostId = 0;

    UPROPERTY()
    int32 LinkId = 0;

    // 仅用于核对预览。正式连接始终由专服按现场重算。
    UPROPERTY()
    uint32 SupportDigest = 0;

    UPROPERTY()
    FGHPartSpec Spec;

    UPROPERTY()
    FIntVector LocalCm = FIntVector::ZeroValue;

    UPROPERTY()
    FIntPoint Offset = FIntPoint::ZeroValue;

    UPROPERTY()
    bool bFreeGround = false;

    // 只调整独立地基。拼接时沿用既有顶面。
    UPROPERTY()
    uint8 LiftSteps = 0;

    UPROPERTY()
    uint8 Opening = 0;

    UPROPERTY()
    int32 TargetId = 0;

    UPROPERTY()
    EGHBuildAction Action = EGHBuildAction::Place;

    UPROPERTY()
    EGHBuildRecipe Recipe = EGHBuildRecipe::Single;

    UPROPERTY()
    FIntPoint EndOffset = FIntPoint::ZeroValue;

    UPROPERTY()
    int32 PreferredLevel = GH::Building::AutoLevel;

    // 柱脚命中只提交端点选择。上件沿用 TargetId，下件及命中位置由专用服复核。
    UPROPERTY()
    int32 LowerId = 0;

    UPROPERTY()
    int32 JointIndex = 0;

    UPROPERTY()
    int32 GroupId = 0;

    UPROPERTY()
    int32 Slot = 0;

    UPROPERTY()
    int32 Revision = 0;

    UPROPERTY()
    int32 TerrainRevision = 0;

    UPROPERTY()
    int32 PlacementRevision = 0;

    // 操作者自己的绞盘代次。旧的收绳或解除请求不能操作下一根绳。
    UPROPERTY()
    int32 WinchSerial = 0;

    UPROPERTY()
    int32 InventoryRevision = 0;

    // 加固只提交所选配方与看到的版本，材料种类、数量由专服查表。
    UPROPERTY()
    int32 WallDefinitionId = 0;

    // 加固、蓝图放置与原址补建共用该报价版本。无需加固墙时填零。
    UPROPERTY()
    int32 WallCatalogVersion = 0;

    UPROPERTY()
    FGuid BlueprintId;

    UPROPERTY()
    bool bMirror = false;

    UPROPERTY()
    int32 SiteRevision = 0;

    UPROPERTY()
    uint32 PartitionDigest = 0;

    UPROPERTY()
    uint8 BlockTool = 0;

    UPROPERTY()
    uint8 BlockMaterial = 0;

    // 仅用于对照预览，权威格号由服务端射线重新计算。
    UPROPERTY()
    int64 StartCell = INDEX_NONE;

    UPROPERTY()
    int64 EndCell = INDEX_NONE;

    bool IsBlueprintAction() const
    {
        return Action == EGHBuildAction::Blueprint || Action == EGHBuildAction::Rebuild;
    }

    bool IsRemoval() const
    {
        return Action == EGHBuildAction::Dismantle || Action == EGHBuildAction::Clear;
    }
};

struct FGHBuildReply
{
    int32 Operation = 0;
    int32 PieceId = 0;
    int32 Revision = 0;
    GH::Building::EPlacement Result = GH::Building::EPlacement::Invalid;
    bool bReplay = false;
    EGHBuildAction Action = EGHBuildAction::Place;
    int32 InventoryRevision = 0;
    FGuid SiteId;
};
