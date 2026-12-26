#pragma once

#include "CoreMinimal.h"
#include "Components/BoxComponent.h"
#include "Settings/GHRuleDefaults.h"
#include "GHHomeBuilding.generated.h"

class UGHBuildingBox;
class AGHGalaxyGameState;

// 同两件之间可以有多个不相连的接面。用上件基准中的实际覆盖范围记录断口，钻孔拆盒不改变它。
USTRUCT()
struct GALAXYHAVENGAMEPLAY_API FGHBrokenFace
{
    GENERATED_BODY()

    static constexpr int32 MaxFaces = 128;

    UPROPERTY()
    int32 LowerId = 0;

    UPROPERTY()
    FVector Min = FVector::ZeroVector;

    UPROPERTY()
    FVector Max = FVector::ZeroVector;

    UPROPERTY()
    int32 Direction = 0;

    bool operator==(const FGHBrokenFace&) const = default;
};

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

// 长度是库存规格，成品的用途由姿态和接触决定。
UENUM()
enum class EGHShape : uint8 { None, Cube, Rod1, Rod2, Rod4 };

USTRUCT()
struct GALAXYHAVENGAMEPLAY_API FGHPartSpec
{
    GENERATED_BODY()
    UPROPERTY() EGHShape Shape = EGHShape::None;
    UPROPERTY() uint8 Material = 0;
    UPROPERTY() uint8 Finish = 0;
    // 局部轴上始终按原始基准排格。零终点表示未截的整根。
    UPROPERTY() double StartCm = 0.;
    UPROPERTY() double EndCm = 0.;
    // 蓝图与请求中保留原字段布局，平端方材只接受零值。
    UPROPERTY() FVector2D StartSlope = FVector2D::ZeroVector;
    UPROPERTY() FVector2D EndSlope = FVector2D::ZeroVector;

    bool operator==(const FGHPartSpec&) const = default;
};

// 由服务端随星球参数同步。配置在创建家园前归一化，规则和预览读取同一份值。
USTRUCT()
struct GALAXYHAVENGAMEPLAY_API FGHBuildTuning
{
    GENERATED_BODY()

    UPROPERTY()
    double FreeDepthCm = GH::Defaults::FreeDepth;

    UPROPERTY()
    double SnapDepthCm = GH::Defaults::SnapDepth;

    UPROPERTY()
    double ContactSkinCm = GH::Defaults::Skin;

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
        TWeakObjectPtr<AGHGalaxyGameState> State;
        FLoadRules(double InScale = Defaults::CapacityScale) : Scale(InScale) {}
    };

    GALAXYHAVENGAMEPLAY_API FLoadRules LoadRules(const UWorld& World);

    // 相机和施工接点共用进入建造时确定的球心。半径随专服调参实时更新。
    struct FBuildArea
    {
        FVector Center;
        double RadiusCm;

        bool Contains(FVector Point) const
        {
            return !Point.ContainsNaN() && FVector::DistSquared(Point,Center) <= FMath::Square(RadiusCm + .001);
        }

        FVector Clamp(FVector Point) const
        {
            return Center + (Point - Center).GetClampedToMaxSize(RadiusCm);
        }

        // 镜头可在球面上瞄向对侧，额外探测一段以显示越界红框。
        double TraceLengthCm() const { return 2. * RadiusCm + 3000.; }
    };

    enum class EPart : uint8 { None, Module };

    struct FBoxPart
    {
        FVector Center;
        FVector Extent;
    };

    struct FMotion
    {
        FTransform Pose;
        FVector Velocity = FVector::ZeroVector;
        FVector Spin = FVector::ZeroVector;
        bool bSleeping = false;
    };

    // 坐标基准由接地方材确定，+Z 朝向地表外侧，单位厘米。
    struct GALAXYHAVENGAMEPLAY_API FPiece
    {
        // 会话内正整数。坐标基准件的 FloorId 等于 Id，碰撞组件的数组下标仅供本地查找。
        int32 Id = 0;
        int32 FloorId = 0;
        EPart Kind = EPart::None;
        FTransform Floor = FTransform::Identity;
        double LoadRatio = -1.; // 预览中本根最大载荷与容量比。
        // Rotation 表示六面四向的基准，Twist 再叠加连续转角。
        uint8 Rotation = 0;
        int32 HostId = 0;
        int32 LinkId = 0; // 第一个副接点。
        TArray<int32> ExtraSupports; // 其余实体接点。断开保留编号，避免已有接点顺移。

        int32 SupportCount() const
        {
            return !ExtraSupports.IsEmpty() ? ExtraSupports.Num()+2 : LinkId ? 2 : int32(HostId != 0);
        }
        int32 SupportAt(int32 Index) const
        {
            if (Index == 0) return HostId;
            if (Index == 1) return LinkId;
            return Index >= 2 && ExtraSupports.IsValidIndex(Index-2) ? ExtraSupports[Index-2] : 0;
        }
        bool ReferencesSupport(int32 Lower) const
        {
            return Lower > 0 && (Lower == HostId || Lower == LinkId || ExtraSupports.Contains(Lower));
        }
        FGHPartSpec Spec;
        FQuat Twist = FQuat::Identity;
        FVector SubCm = FVector::ZeroVector;
        FIntVector LocalCm = FIntVector::ZeroValue; // 切后方材轴线中点，以所属基准为原点。
        int32 GuideAxis = INDEX_NONE; // 对齐约束的局部轴，仅用于绘制辅助线。
        FVector Footing(int32 Index) const;
        // 仅原址记录需要区分独立和拼接的探地深度，普通静态复制直接沿用最终形状。
        bool bSnappedRoot = false;
        // 接触地形的实体盒数量。FloorId 只标记坐标基准，不能替代真实接触。
        uint16 Contacts = 0;
        // 组号取脱落组最小成员 ID。清理后仅保留已删除的历史记录。
        int32 GroupId = 0;
        FGHDrillShape Drill;
        bool CutLocal(FVector Point, double Radius);
        bool HasFooting(int32 Index) const;

        bool Owns(const UGHBuildingBox* Box) const;
        TArray<FBoxPart> CollisionBoxes() const;
        // 整对断开记录相邻件编号，局部断面另存几何范围。
        TArray<int32> BrokenSupports;
        TArray<FGHBrokenFace> BrokenFaces;
        // 实例受到的材料伤害独立于钻孔和断边。局部修补不重建几何。
        int32 ModuleDamage = 0;
        // 现场实例号和逐级组号。仅用于选组和再采集，不产生支撑关系。
        TArray<int32> AssemblyPath;
        bool bRemoved = false;
        // 服务端关闭家园时仅在每组最小 ID 上暂存运动，重开后交回物理场景。
        TSharedPtr<FMotion> Motion;
        TWeakObjectPtr<UGHBuildingBox> Body;
        // 是否持有建造坐标系。拼接件和基准件都按实际接触判定支撑。
        bool GroundModule() const { return Kind == EPart::Module && Id > 0 && Id == FloorId; }
        bool Fixed() const { return !bRemoved && !GroupId && !Motion; }
        bool Supports(const FPiece& Upper) const;
        double MassKg() const;
        FVector Extent() const;
        FTransform Pose() const;
    };

    GALAXYHAVENGAMEPLAY_API void JointMarkers(const FPiece& Lower, const FPiece& Upper, TArray<FVector>& Markers);
    GALAXYHAVENGAMEPLAY_API int32 JointCount(TConstArrayView<FPiece> Parts, const FPiece& Upper);

    inline uint64 JointId(const FPiece& Upper, const FPiece& Lower)
    {
        return (uint64(Upper.Id) << 32) | uint64(Lower.Id);
    }

    // 拆除预览跳过目标本身，保留所有邻件与断边。正式结算使用已标记移除的暂存图。
    GALAXYHAVENGAMEPLAY_API TArray<TArray<int32>> DetachedGroups(const TArray<FPiece>& Pieces, int32 FloorId,
        TConstArrayView<uint64> Broken = {}, FLoadRules Rules = {}, int32 RemoveId = 0);

    enum class EPlacement : uint8 { Ready, Miss, TooFar, Blocked, NeedFloor, NeedSupport, Buried, Occupied, Overload, Stale, Invalid, Shortage, Undamaged, Cooldown, BrokenJoint, NeedPost, NoChange, Limit, Conflict, MillInUse };

    struct FStructureEdit
    {
        TArray<FPiece> Pending;
        TArray<int32> Changed;
    };

    // 爆破球与剩余实体相交才移除方材。以厘米计，命中后由服务端统一复核支撑并提交。
    GALAXYHAVENGAMEPLAY_API EPlacement PlanBlast(const TArray<FPiece>& Pieces, FVector Center,
        double Radius, FStructureEdit& Edit);

    // 仅对主动拆除生效。接头、爆破和组合框选仍可选中同一构件。
    GALAXYHAVENGAMEPLAY_API EPlacement CheckDismantle(UWorld& World, const FPiece& Target);
    GALAXYHAVENGAMEPLAY_API FText PlacementMessage(EPlacement Result);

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
