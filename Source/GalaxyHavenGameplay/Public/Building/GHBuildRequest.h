#pragma once

#include "CoreMinimal.h"
#include "Building/GHPartShape.h"
#include "GHBuildRequest.generated.h"

UENUM()
enum class EGHBuildAction : uint8 { Place, Dismantle, Clear, Shorten, Blast, Winch, Reel, Release, Block, StrikeJoint, Blueprint };

UENUM()
enum class EGHBuildPattern : uint8 { One, Line, Plane, Volume, Span };

// 只描述射线、构件选择和预览所见。命中与接面供复核，不能指定新构件的姿态和 ID。
USTRUCT()
struct FGHBuildRequest
{
    GENERATED_BODY()

    UPROPERTY()
    FVector Eye = FVector::ZeroVector;

    UPROPERTY()
    FVector Aim = FVector::ZeroVector;

    // 两点跨接使用同一视点的两条射线，由服务端重新求交。
    UPROPERTY()
    FVector EndAim = FVector::ZeroVector;

    UPROPERTY()
    FVector Hit = FVector::ZeroVector;

    // 复核基准点，避免边界两侧选到不同方向。
    UPROPERTY()
    FVector ExpectedFloor = FVector::ZeroVector;

    UPROPERTY()
    uint8 Kind = 0;

    UPROPERTY()
    uint8 Turns = 0;

    UPROPERTY()
    int32 HostId = 0;

    UPROPERTY()
    int32 LinkId = 0;

    // 仅用于核对预览。正式连接始终由专服按现场重算。
    UPROPERTY()
    uint32 SupportDigest = 0;

    UPROPERTY()
    FGHPartSpec Spec;

    UPROPERTY() FQuat Twist = FQuat::Identity;
    UPROPERTY() bool bFreeAlign = false;
    // 手动转回零度也要保留玩家指定的朝向，不影响端点的位置吸附。
    UPROPERTY() bool bManualRotation = false;
    UPROPERTY() bool bAutoStock = false;
    UPROPERTY() bool bCutStart = false;
    UPROPERTY() int32 Layers = 1;
    UPROPERTY() double LengthCm = 0.;
    UPROPERTY() TArray<double> SeamsCm;
    UPROPERTY() TArray<uint8> SegmentMaterials;

    UPROPERTY()
    FIntVector LocalCm = FIntVector::ZeroValue;

    // 按接触面的两条切轴记录厘米偏移。服务端独立求交并复算落点。
    UPROPERTY()
    FIntPoint FaceOffset = FIntPoint::ZeroValue;

    static constexpr int32 MaxOffsetCm = 1024 * GH::Building::Module::PitchCm;
    bool ValidOffset() const
    {
        return FaceOffset.X >= -MaxOffsetCm && FaceOffset.X <= MaxOffsetCm &&
            FaceOffset.Y >= -MaxOffsetCm && FaceOffset.Y <= MaxOffsetCm;
    }

    UPROPERTY()
    int32 TargetId = 0;

    UPROPERTY()
    EGHBuildAction Action = EGHBuildAction::Place;

    UPROPERTY()
    EGHBuildPattern Pattern = EGHBuildPattern::One;

    // 展开面法线的有向轴（±1、±2、±3）。仅供复核，专服按两条射线重算。
    UPROPERTY()
    int8 DragFace = 0;

    UPROPERTY()
    FIntPoint EndOffset = FIntPoint::ZeroValue;

    // 接头命中只提交接面选择。上件沿用 TargetId，下件及命中位置由专用服复核。
    UPROPERTY()
    int32 LowerId = 0;

    UPROPERTY()
    int32 JointIndex = 0;

    UPROPERTY()
    int32 GroupId = 0;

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

    UPROPERTY()
    FGuid BlueprintId;

    UPROPERTY()
    bool bMirror = false;

    UPROPERTY()
    uint32 PartitionDigest = 0;

    UPROPERTY()
    uint8 BlockTool = 0;

    bool operator==(const FGHBuildRequest&) const = default;

    // 比对专服复算结果时，现场修订另按实际影响范围复核。重放去重仍比较原请求全部字段。
    bool MatchesIntent(FGHBuildRequest Computed) const
    {
        Computed.Revision = Revision;
        Computed.TerrainRevision = TerrainRevision;
        return StaticStruct()->CompareScriptStruct(&Computed, this, 0);
    }

    bool IsBlueprintAction() const
    {
        return Action == EGHBuildAction::Blueprint;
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
};
