#pragma once

#include "CoreMinimal.h"
#include "Building/GHPartShape.h"
#include "GHBuildRequest.generated.h"

UENUM()
enum class EGHBuildAction : uint8 { Place, Dismantle, Clear, Shorten, Blast, Winch, Reel, Release, Block, StrikeJoint, Blueprint };

UENUM()
enum class EGHBuildPattern : uint8 { One, Line, Plane, Volume, Span };

// 终点可来自另一个视角。方向确定后，直线锁延伸轴，平面和体积锁展开面法向。
USTRUCT()
struct FGHDragRay
{
    GENERATED_BODY()

    UPROPERTY()
    FVector Eye = FVector::ZeroVector;

    UPROPERTY()
    FVector Aim = FVector::ZeroVector;

    UPROPERTY()
    int8 Axis = -1;

    FGHDragRay() = default;
    FGHDragRay(FVector Origin, FVector Direction) : Eye(Origin), Aim(Direction) {}
    bool operator==(const FGHDragRay&) const = default;
    bool Valid() const
    {
        return Axis >= -1 && Axis < 3 && !Eye.ContainsNaN() && !Aim.ContainsNaN() && Aim.IsNormalized();
    }
};

// 自动抓点可能落在光标旁的另一格。手调起步保留格差，只对原构件的同一侧面生效。
USTRUCT()
struct FGHSeatBias
{
    GENERATED_BODY()

    UPROPERTY() int32 HostId = 0;
    UPROPERTY() int8 Side = 0;
    // 接面沿原料轴记录一维格差，地面沿网格记录二维格差。
    UPROPERTY() int8 U = 0;
    UPROPERTY() int8 V = 0;
    bool SurfacePoint() const { return HostId > 0 && !Side && !U && !V; }
    bool operator==(const FGHSeatBias&) const = default;
};

// 抓点相对整件旋转前的包围盒归一化。接点与可用格位仍从现场重算。
USTRUCT()
struct FGHGrip
{
    GENERATED_BODY()

    // 自动吸附只记录局部候选序号。拖建复用按下时的解，坐标和合法性始终由现场重算。
    static constexpr uint8 MaxSeats = 5;
    UPROPERTY() uint8 Seat = 0;
    UPROPERTY() bool bManual = false;
    UPROPERTY() FVector Local = FVector::ZeroVector;
    UPROPERTY() FGHSeatBias Bias;

    bool operator==(const FGHGrip&) const = default;
    bool Valid() const
    {
        if (!bManual) return Seat < MaxSeats && Local.IsZero() && Bias == FGHSeatBias{};
        if (Seat || Local.ContainsNaN() || Local.GetAbsMax() > 1.) return false;
        if (Bias.Side) return Bias.HostId > 0 && Bias.Side >= -2 && Bias.Side <= 2 && Bias.U && !Bias.V;
        return Bias.HostId >= 0 && Bias.U >= -1 && Bias.U <= 1 && Bias.V >= -1 && Bias.V <= 1;
    }
};

// 只描述射线、构件选择和预览所见。命中与接面供复核，不能指定新构件的姿态和 ID。
USTRUCT()
struct FGHBuildRequest
{
    GENERATED_BODY()

    UPROPERTY()
    FVector Eye = FVector::ZeroVector;

    UPROPERTY()
    FVector Aim = FVector::ZeroVector;

    UPROPERTY()
    FGHDragRay Drag;

    // 两条射线各自吸附的端头。绝对值为构件编号，正负对应局部 ±Z，零为未吸附。
    // 只允许在退出半径内保留同一端，专服重新计算投影、首击与合法性。
    UPROPERTY()
    FIntPoint SnapEnds = FIntPoint::ZeroValue;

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
    UPROPERTY() FGHGrip Grip;
    UPROPERTY() bool bAutoStock = false;
    UPROPERTY() bool bCutStart = false;
    UPROPERTY() int32 Layers = 1;
    UPROPERTY() double LengthCm = 0.;
    UPROPERTY() TArray<double> SeamsCm;
    UPROPERTY() TArray<uint8> SegmentMaterials;

    UPROPERTY()
    FIntVector LocalCm = FIntVector::ZeroValue;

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
    uint32 CoverageGeneration = 0;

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
        Computed.CoverageGeneration = CoverageGeneration;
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
