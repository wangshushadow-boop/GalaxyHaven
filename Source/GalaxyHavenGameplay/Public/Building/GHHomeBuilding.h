#pragma once

#include "CoreMinimal.h"
#include "Components/BoxComponent.h"
#include "Building/GHWall.h"
#include "Building/GHWallSurface.h"
#include "Settings/GHRuleDefaults.h"
#include "GHHomeBuilding.generated.h"

class UGHBuildingBox;

// 未切削时沿用原始构件，首刀后只传剩余的局部实体。动态组允许单个成员被完全清空。
USTRUCT()
struct GALAXYHAVENGAMEPLAY_API FGHDrillShape
{
    GENERATED_BODY()

    static constexpr int32 MaxBoxes = 128;
    UPROPERTY() TArray<FBox> Boxes;
    UPROPERTY() float Remaining = 1.f;
    bool operator==(const FGHDrillShape&) const = default;
    bool Edited() const { return Remaining < 1.f; }
    bool Valid() const;
    bool Connected() const;
};

// 由服务端随星球参数同步。配置在创建家园前归一化，规则和预览读取同一份值。
USTRUCT()
struct GALAXYHAVENGAMEPLAY_API FGHBuildTuning
{
    GENERATED_BODY()

    UPROPERTY()
    int32 LiftStepCm = GH::Defaults::LiftStep;

    UPROPERTY()
    int32 MaxLiftSteps = GH::Defaults::MaxLift;

    UPROPERTY()
    double FreeDepthCm = GH::Defaults::FreeDepth;

    UPROPERTY()
    double SnapDepthCm = GH::Defaults::SnapDepth;

    UPROPERTY()
    double MinGroundDot = GH::Defaults::MinDot;

    UPROPERTY()
    double ContactSkinCm = GH::Defaults::Skin;

    UPROPERTY()
    double DecorInsetCm = GH::Defaults::Inset;

    UPROPERTY()
    double SnapEnterCm = GH::Defaults::SnapEnter;

    UPROPERTY()
    double SnapExitCm = GH::Defaults::SnapExit;

    void Normalize();
};

namespace GH::Building
{
    GALAXYHAVENGAMEPLAY_API FGHBuildTuning Tuning(const UWorld& World);
    GALAXYHAVENGAMEPLAY_API int32 PlacementVersion(const UWorld& World);
    GALAXYHAVENGAMEPLAY_API double CapacityScale(const UWorld& World);

    struct FLoadRules
    {
        double Scale;
        double DeckMarginCm;
        FLoadRules(double InScale = Defaults::CapacityScale, double InMargin = Defaults::DeckMargin)
            : Scale(InScale), DeckMarginCm(InMargin) {}
    };

    GALAXYHAVENGAMEPLAY_API FLoadRules LoadRules(const UWorld& World);

    inline constexpr uint8 JointHealth = 100;
    inline constexpr double PostJointOffset = 8.;

    // 建造射线保留近场一段，覆盖最大施工半径并给命中点留出余量。
    inline constexpr double ViewRadiusCm = 1300.;

    enum class EPart : uint8 { Foundation, Wall, Post, Beam, Roof, Block, Deck, StairDeck, Stairs, Fence, Decor };

    GALAXYHAVENGAMEPLAY_API int32 TurnDegrees(const UWorld& World, EPart Kind);

    inline bool IsRoot(EPart Kind) { return Kind == EPart::Foundation || Kind == EPart::Fence; }
    inline bool IsDeck(EPart Kind) { return Kind == EPart::Deck || Kind == EPart::StairDeck; }

    struct FMotion
    {
        FTransform Pose;
        FVector Velocity = FVector::ZeroVector;
        FVector Spin = FVector::ZeroVector;
        bool bSleeping = false;
    };

    // 局部原点在地基上表面中心，+Z 朝向地表外侧，单位厘米。
    struct GALAXYHAVENGAMEPLAY_API FPiece
    {
        // 会话内正整数。地基本身的 FloorId 等于 Id，碰撞组件的数组下标仅供本地查找。
        int32 Id = 0;
        int32 FloorId = 0;
        EPart Kind = EPart::Foundation;
        FTransform Floor = FTransform::Identity;
        int32 Slot = 0;
        // 结构件以槽为基准，局部旋转每档 15 度。自由落点按根局部厘米量化。
        uint8 Level = 0;
        uint8 Rotation = 0;
        int32 HostId = 0;
        FIntPoint Offset = FIntPoint::ZeroValue;
        int32 GuideId = 0; // 仅选位时保留，不能为建筑提供支撑。
        int32 GuideAxis = INDEX_NONE; // 对齐约束的局部轴，仅用于绘制辅助线。
        FVector Footing(int32 Index) const;
        double FoundationDepth = 40;
        // 仅原址记录需要区分独立和拼接的探地深度，普通静态复制直接沿用最终形状。
        bool bSnappedRoot = false;
        // 地基下方的九个采样点。拆下、脱落的构件都不再提供连接。
        uint16 Contacts = 0x1ff;
        // 组号取脱落组最小成员 ID。清理后仅保留已删除的历史记录。
        int32 GroupId = 0;
        // 整墙首次编辑前不分配格子。分片各有结构 ID，WallId 始终指向原墙。
        int32 WallId = 0;
        // 改建分配新 ID，后续开洞、破裂和脱落沿用原墙类型。
        bool bLeftStairs = false;
        bool bStone = false;
        EGHWallSurface Surface = EGHWallSurface::Stone;
        int32 WallDefinitionId = 0; // 对应 Walls.Id。材质相同的加固方案也可能有不同用料。
        bool bDoorFrame = false;
        TArray<uint8> Cells;
        TArray<FGHWallDamage> WallDamage;
        FGHDrillShape Drill;
        bool CutLocal(FVector Point, double Radius);
        bool HasFooting(int32 Index) const;

        const FWallMaterial& WallProfile() const
        {
            return WallMaterial(bStone ? Surface : EGHWallSurface::Wood);
        }
        int32 OriginalId() const { return WallId ? WallId : Id; }
        bool Owns(const UGHBuildingBox* Box) const;
        TArray<Wall::FBoxPart> CollisionBoxes() const;
        // 整对断开沿用下层件编号。柱脚两侧独立累计损伤，编号随柱件保留到清理。
        TArray<int32> BrokenSupports;
        uint8 JointDamageA = 0;
        uint8 JointDamageB = 0;
        uint8 JointDamage(uint8 Index) const
        {
            check(Index < 2);
            return Index == 0 ? JointDamageA : JointDamageB;
        }
        bool bRemoved = false;
        // 服务端关闭家园时仅在每组最小 ID 上暂存运动，重开后交回物理场景。
        TSharedPtr<FMotion> Motion;
        TWeakObjectPtr<UGHBuildingBox> Body;
        bool Fixed() const { return !bRemoved && !GroupId && !Motion; }
        bool Supports(const FPiece& Upper) const;
        bool HasSupportJoint(const FPiece& Upper) const;
        double MassKg() const;
        FVector Extent() const;
        FTransform Pose() const;
    };

    inline uint64 JointId(const FPiece& Upper, const FPiece& Lower)
    {
        return (uint64(Upper.Id) << 32) | uint64(Lower.Id);
    }

    // 两个正 int32 编号各空出一位。整对、A、B 三种断边互不重叠。
    inline uint64 PostJointId(const FPiece& Upper, const FPiece& Lower, uint8 Index)
    {
        check(Index < 2);
        return JointId(Upper, Lower) | (uint64(1) << (Index == 0 ? 31 : 63));
    }

    // 拆除预览跳过目标本身，保留所有邻件与断边。正式结算使用已标记移除的暂存图。
    GALAXYHAVENGAMEPLAY_API TArray<TArray<int32>> DetachedGroups(const TArray<FPiece>& Pieces, int32 FloorId,
        TConstArrayView<uint64> Broken = {}, FLoadRules Rules = {}, int32 RemoveId = 0);

    enum class EPlacement : uint8 { Ready, Miss, TooFar, Blocked, NeedFloor, NeedSupport, Uneven, Occupied, Overload, Stale, Invalid, Shortage, Undamaged, Cooldown, BrokenJoint, NeedPost, NeedWholeWall, NoChange, Limit, Conflict, MillInUse };

    GALAXYHAVENGAMEPLAY_API EPlacement StrikePostJoint(FPiece& Post, const FPiece& Floor, uint8 Index);

    struct FWallEdit
    {
        TArray<FPiece> Pending;
        TArray<int32> Changed;
    };

    // 已有墙按原墙编号编辑。首次在空槽铺设时传入地基或楼板编号及其边号。
    EPlacement PlanWall(const TArray<FPiece>& Pieces, int32 TargetId, FVector From, FVector To,
        Wall::EStroke Stroke, FPiece& Preview, FWallEdit* Edit, int32 NewSlot = INDEX_NONE,
        Wall::EOpening Opening = Wall::EOpening::Free, FLoadRules Rules = {});

    // 世界坐标和半径均用厘米。命中后整批暂存，由服务端统一复核支撑、移交并提交。
    GALAXYHAVENGAMEPLAY_API EPlacement PlanBlast(const TArray<FPiece>& Pieces, FVector Center,
        double Radius, FWallEdit& Edit, int32 OnlyWallId = 0);

    // 仅对主动拆除生效。接头、爆破和蓝图采集仍可选中同一构件。
    GALAXYHAVENGAMEPLAY_API EPlacement CheckDismantle(UWorld& World, const FPiece& Target);
    GALAXYHAVENGAMEPLAY_API FText PlacementMessage(EPlacement Result);

    // 同一放置规则同时用于预览和提交，试放不会改变已建构件。
    GALAXYHAVENGAMEPLAY_API TArray<int32> Failures(const TArray<FPiece>& Pieces, const FTransform& Floor,
        const FPiece* Candidate = nullptr, FLoadRules Rules = {});

    int32 NearestEdge(FVector Local);

    // 已确认地表并给定地基坐标系。在地板投影上吸附，复核槽位、接头和承重。
    EPlacement PlanStructure(const TArray<FPiece>& Pieces, FVector Local, int32 Turns, FPiece& Out,
        int32 PreferredSlot = INDEX_NONE, FLoadRules Rules = {});

    GALAXYHAVENGAMEPLAY_API EPlacement Plan(const UWorld& World, FVector Center, const TArray<FPiece>& Pieces,
        const FHitResult& Hit, EPart Kind, int32 Turns, bool bFreeGround, int32 LiftSteps,
        FPiece& Out, int32& TargetId, int32 Rotation = 0, int32 PreferredSlot = INDEX_NONE, int32 GuideId = 0,
        FText* Hint = nullptr);
}

// 由碰撞直接定位家园中的构件，预览不参与射线与物理查询。
UCLASS()
class GALAXYHAVENGAMEPLAY_API UGHBuildingBox : public UBoxComponent
{
    GENERATED_BODY()
public:
    int32 PieceIndex = INDEX_NONE;
    void Bind(int32 Index);

private:
    UFUNCTION()
    void Impact(UPrimitiveComponent* Self, AActor* OtherActor, UPrimitiveComponent* Other, FVector Impulse, const FHitResult& Hit);
};
