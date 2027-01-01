#pragma once

#include "CoreMinimal.h"
#include "Components/BoxComponent.h"
#include "Misc/TVariant.h"
#include "Settings/GHRuleDefaults.h"
#include "GHHomeBuilding.generated.h"

class UGHBuildingBox;
class UGHBuildingState;

// 同两件之间可以有多个不相连的接面。用上件基准中的实际覆盖范围记录断口，钻孔拆盒不改变它。
struct GALAXYHAVENGAMEPLAY_API FGHBrokenFace
{
    static constexpr int32 MaxFaces = 128;
    int32 LowerId = 0;
    FVector Min = FVector::ZeroVector;
    FVector Max = FVector::ZeroVector;
    int32 Direction = 0;

    bool operator==(const FGHBrokenFace&) const = default;
};

struct FGHVoxelSolid;
struct FGHRegionView;

// 每层只有一种表示。完整件和空件不分配内存，复杂件的只读位图在快照之间共享。
struct GALAXYHAVENGAMEPLAY_API FGHDrillShape
{
    static constexpr int32 MaxBoxes = 128;
    float Remaining = 1.f;
    bool operator==(const FGHDrillShape& Other) const;
    bool Edited() const { return Remaining < 1.f; }
    int32 NumBoxes() const;
    FBox Box(int32 Index) const;
    FGHRegionView Regions() const;
    SIZE_T GetAllocatedSize() const;
    bool Voxelized() const { return Storage.IsType<FGrid>(); }
    int32 VoxelBytes() const;
    // 仅在修改边界时展开，完成编辑后按成本重新选择表示。
    TArray<FBox>& Materialize();
    bool Optimize(const FBox& Stock);
    bool Valid(const FBox* Stock = nullptr) const;
    bool Serialize(FArchive& Ar);
    // 两个形状已经过校验且具有相同毛坯范围。Rotation 将另一件转入本件局部轴。
    bool Covers(const FGHDrillShape& Other, FQuat Rotation = FQuat::Identity) const;

private:
    friend struct FGHVoxelSolid;
    using FGrid = TSharedRef<const FGHVoxelSolid>;
    TVariant<TArray<FBox>,FGrid> Storage;
};

// 逐个读取局部盒。体素只展开当前访问的区域，不在每次碰撞、吸附或渲染时重建集合。
struct FGHRegionView
{
    const FGHDrillShape* Shape;
    const FBox* Stock = nullptr;
    int32 Num() const { return Stock ? 1 : Shape->NumBoxes(); }
    bool IsEmpty() const { return Num() == 0; }
    FBox operator[](int32 I) const { return Stock ? *Stock : Shape->Box(I); }
    struct FIterator
    {
        const FGHRegionView* View;
        int32 Index;
        FBox operator*() const { return (*View)[Index]; }
        void operator++() { ++Index; }
        bool operator!=(const FIterator& Other) const { return Index != Other.Index; }
    };
    FIterator begin() const { return {this,0}; }
    FIterator end() const { return {this,Num()}; }
};

inline FGHRegionView FGHDrillShape::Regions() const { return {this}; }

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

    bool operator==(const FGHPartSpec&) const = default;
};

// 由服务端随星球参数同步。配置在创建家园前归一化，规则和预览读取同一份值。
USTRUCT()
struct GALAXYHAVENGAMEPLAY_API FGHBuildTuning
{
    GENERATED_BODY()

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
    namespace Geometry { inline constexpr double DrillStepCm = 5.; }
    class FBuildingGrid;

    GALAXYHAVENGAMEPLAY_API FGHBuildTuning Tuning(const UWorld& World);
    GALAXYHAVENGAMEPLAY_API int32 PlacementVersion(const UWorld& World);
    GALAXYHAVENGAMEPLAY_API double CapacityScale(const UWorld& World);

    struct FLoadRules
    {
        double Scale;
        TWeakObjectPtr<UGHBuildingState> State;
        FLoadRules(double InScale = Defaults::CapacityScale) : Scale(InScale) {}
    };

    GALAXYHAVENGAMEPLAY_API FLoadRules LoadRules(const UWorld& World);

    enum class EPart : uint8 { None, Module };
    enum class EGeometryEdit : uint8 { Design, Damage };

    // 共用入钻平面。起终点重合为圆孔，连续采样形成扫掠槽。尺寸单位为厘米。
    struct GALAXYHAVENGAMEPLAY_API FOpening
    {
        FVector Start = FVector::ZeroVector;
        FVector End = FVector::ZeroVector;
        FVector Inward = FVector::ZeroVector;
        double Radius = 0.;
        double Depth = 0.;

        FOpening TransformBy(const FTransform& Into) const
        {
            return {Into.TransformPosition(Start),Into.TransformPosition(End),
                Into.TransformVectorNoScale(Inward),Radius,Depth};
        }
    };

    struct FMotion
    {
        FTransform Pose;
        FVector Velocity = FVector::ZeroVector;
        FVector Spin = FVector::ZeroVector;
        bool bSleeping = false;
        bool bFromFire = false;
    };

    // 固定构件与残件共用局部形状。计算碰撞、质量和网格不依赖支撑或世界姿态。
    struct GALAXYHAVENGAMEPLAY_API FPartGeometry
    {
        EPart Kind = EPart::None;
        FGHPartSpec Spec;
        // 现场只读实际余料。仅当战损改变实体时保留设计基线，完好件无需维护两份形状。
        FGHDrillShape Drill;
        TOptional<FGHDrillShape> Undamaged{};

        const FGHDrillShape& DesignShape() const { return Undamaged.IsSet() ? Undamaged.GetValue() : Drill; }
        bool SameGeometry(const FPartGeometry& Other) const
        {
            return Kind == Other.Kind && Spec == Other.Spec && Drill == Other.Drill && Undamaged == Other.Undamaged;
        }
        void MirrorY();

        // 规格决定保守范围。绘制可以只给规格，现场碰撞还要求已指定构件类型。
        FBox StockBounds() const;
        // 施工、落地与展示使用余料的实际投影。空间索引仍以原材保守筛选。
        FBox SolidBoundsIn(const FTransform& Into) const;
        FVector Extent() const;
        // 返回的视图借用 Stock 或本件的有序余盒。断口追溯可指定使用未钻孔的原材。
        FGHRegionView Regions(FBox& Stock, bool bUndrilled = false) const;
        int32 BoxCount() const { return Kind == EPart::Module ? (Drill.Edited() ? Drill.NumBoxes() : 1) : 0; }
        FBox LocalBox(int32 Index) const;
        bool ContainsLocal(const FVector& Point) const;
        // 碰撞查询沿用中心和半尺寸重建边界，实体查询直接读取钻孔余料。
        double LocalDistanceSquared(const FVector& Point, bool bCollision = false) const;
        double VolumeCm3() const;
        FVector LocalCentroid() const;
        float RemainingFraction() const { return Drill.Remaining; }
        bool ValidGeometry() const;
        bool Connected() const;
        FVector LocalFooting(int32 Index, FVector Down) const;
        FVector LocalBurialSample() const;
        double MassKg() const;
    };

    // 现场与同步快照共享的构件数据。坐标基准由接地方材确定，+Z 朝向地表外侧，单位厘米。
    struct GALAXYHAVENGAMEPLAY_API FPieceState : FPartGeometry
    {
        // 会话内正整数。坐标基准件的 FloorId 等于 Id，碰撞组件的数组下标仅供本地查找。
        int32 Id = 0;
        int32 FloorId = 0;
        FTransform Floor = FTransform::Identity;
        // Rotation 表示六面四向的基准，Twist 再叠加连续转角。
        uint8 Rotation = 0;
        int32 HostId = 0;
        int32 LinkId = 0; // 第一个副接点。
        TArray<int32> ExtraSupports; // 其余实体接点。断开保留编号，避免已有接点顺移。
        FQuat Twist = FQuat::Identity;
        FVector SubCm = FVector::ZeroVector;
        FIntVector LocalCm = FIntVector::ZeroValue; // 切后方材轴线中点，以所属基准为原点。
        // 接触地形的实体盒数量。FloorId 只标记坐标基准，不能替代真实接触。
        uint16 Contacts = 0;
        // 组号取脱落组最小成员 ID。清理后仅保留已删除的历史记录。
        int32 GroupId = 0;
        // 整对断开记录相邻件编号，局部断面另存几何范围。
        TArray<int32> BrokenSupports;
        TArray<FGHBrokenFace> BrokenFaces;
        // 实例受到的材料伤害独立于钻孔和断边。局部修补不重建几何。
        int32 ModuleDamage = 0;
        // 现场实例号和逐级组号。仅用于选组和再采集，不产生支撑关系。
        TArray<int32> AssemblyPath;
        bool bRemoved = false;

        // 新增持久字段时必须同时加入这里，并更新相等比较、分页摘要和差量编码。
        enum class EField : uint8
        {
            Kind, Spec, Drill, Undamaged, Id, FloorId, Floor, Rotation, HostId, LinkId, ExtraSupports,
            Twist, SubCm, LocalCm, Contacts, GroupId, BrokenSupports, BrokenFaces, ModuleDamage,
            AssemblyPath, Removed, Count
        };
        template<typename F>
        void VisitFields(F&& Visit) const
        {
            Visit(EField::Kind, Kind); Visit(EField::Spec, Spec); Visit(EField::Drill, Drill);
            Visit(EField::Undamaged, Undamaged); Visit(EField::Id, Id); Visit(EField::FloorId, FloorId);
            Visit(EField::Floor, Floor); Visit(EField::Rotation, Rotation); Visit(EField::HostId, HostId);
            Visit(EField::LinkId, LinkId); Visit(EField::ExtraSupports, ExtraSupports); Visit(EField::Twist, Twist);
            Visit(EField::SubCm, SubCm); Visit(EField::LocalCm, LocalCm); Visit(EField::Contacts, Contacts);
            Visit(EField::GroupId, GroupId); Visit(EField::BrokenSupports, BrokenSupports);
            Visit(EField::BrokenFaces, BrokenFaces); Visit(EField::ModuleDamage, ModuleDamage);
            Visit(EField::AssemblyPath, AssemblyPath); Visit(EField::Removed, bRemoved);
        }
        static_assert(int32(EField::Count) == 21);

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
        void ResetSupports(int32 Host = 0)
        {
            HostId = Host;
            LinkId = 0;
            ExtraSupports.Reset();
        }
        void AppendSupport(int32 Lower)
        {
            if (!HostId) HostId = Lower;
            else if (!LinkId) LinkId = Lower;
            else ExtraSupports.Add(Lower);
        }
        // 映射为零的接点移除，保留原顺序。断口历史归各操作处理。
        void RemapSupports(TFunctionRef<int32(int32)> Map);
        bool ReferencesSupport(int32 Lower) const
        {
            return Lower > 0 && (Lower == HostId || Lower == LinkId || ExtraSupports.Contains(Lower));
        }

        // 是否持有建造坐标系。拼接件和基准件都按实际接触判定支撑。
        bool GroundModule() const { return Kind == EPart::Module && Id > 0 && Id == FloorId; }
        bool Anchored() const { return Contacts && Connected(); }
        // 主动加工的缺口属于设计。实例战损、材料伤害和断口不能作为设计复用。
        bool Intact() const
        {
            return !Undamaged.IsSet() && !ModuleDamage && BrokenSupports.IsEmpty() && BrokenFaces.IsEmpty();
        }
        FTransform Pose() const;
    };

    // 场景独有状态不进入快照，各端从同步数据独立重建。
    struct GALAXYHAVENGAMEPLAY_API FPiece : FPieceState
    {
        int32 GuideAxis = INDEX_NONE; // 对齐约束的局部轴，仅用于绘制辅助线。
        // 服务端关闭家园时仅在每组最小 ID 上暂存运动，重开后交回物理场景。
        TSharedPtr<FMotion> Motion{};
        TWeakObjectPtr<UGHBuildingBox> Body{};

        FVector Footing(int32 Index) const;
        bool CutLocal(FVector Point, double Radius, EGeometryEdit Edit = EGeometryEdit::Design);
        bool HasFooting(int32 Index) const;
        bool Owns(const UGHBuildingBox* Box) const;
        bool CanReuseBody(const FPiece& Previous) const;
        bool Fixed() const { return !bRemoved && !GroupId && !Motion; }
        // 支撑和库存只依赖固定记录，现场交互还要求本端已激活碰撞。
        bool Active() const { return Fixed() && Body.IsValid(); }
        bool Supports(const FPiece& Upper) const;
        FBox WorldBounds() const; // 按完整规格计算，钻孔只影响余料精确判定。
    };

    GALAXYHAVENGAMEPLAY_API void JointMarkers(const FPiece& Lower, const FPiece& Upper, TArray<FVector>& Markers);
    GALAXYHAVENGAMEPLAY_API int32 JointCount(TConstArrayView<FPiece> Parts, const FPiece& Upper);

    inline uint64 JointId(int32 Upper, int32 Lower)
    {
        return (uint64(Upper) << 32) | uint64(Lower);
    }
    inline uint64 JointId(const FPiece& Upper, const FPiece& Lower) { return JointId(Upper.Id,Lower.Id); }
    inline bool JointBroken(const FPiece& A, const FPiece& B)
    {
        return A.BrokenSupports.Contains(B.Id) || B.BrokenSupports.Contains(A.Id);
    }
    inline int32 JointUpperId(uint64 Key) { return int32(Key >> 32); }
    inline int32 JointLowerId(uint64 Key) { return int32(uint32(Key)); }

    // 只读试算。仅当移除指定下标后其余构件都能保持固定时允许拆除。
    GALAXYHAVENGAMEPLAY_API bool CanRemoveWithoutCollapse(const TArray<FPiece>& Pieces, int32 Index, FLoadRules Rules);

    enum class EPlacement : uint8 { Ready, Miss, TooFar, Blocked, NeedFloor, NeedSupport, Buried, Occupied, Overload, Stale, Invalid, Shortage, Undamaged, Cooldown, BrokenJoint, NeedPost, NoChange, Limit, Conflict, MillInUse, Pending, Denied, Protected, Burning };

    struct FStructureEdit
    {
        // Pending 中每条变更只对应一个现场槽位。未修改的构件直接从现场读取。
        TArray<FPiece> Pending;
        TArray<int32> Changed;
        FPiece& Add(int32 Index, const FPiece& Part);

        // 施工和几何编辑按实际接触重算。仅失锚或断开接头时沿用原图。
        TSet<int32> ContactIds;
        bool bRejectDuplicate = false;
        // 新片编号到原件编号，仅在本次提交时迁移接头和附着点。
        TMap<int32,int32> FragmentSources;
    };

    // 仅已校验的现场可以传入配套网格。独立输入先检查整表，再对球内余料切削分片。
    GALAXYHAVENGAMEPLAY_API EPlacement PlanBlast(const TArray<FPiece>& Pieces, FVector Center,
        double Radius, FStructureEdit& Edit, const FBuildingGrid* Grid = nullptr);

    // 仅对主动拆除生效。接头、爆破和组合框选仍可选中同一构件。
    GALAXYHAVENGAMEPLAY_API EPlacement CheckDismantle(UWorld& World, const FPiece& Target);
    // 批量拆改每笔仅遍历一次在用设施。
    GALAXYHAVENGAMEPLAY_API TSet<int32> ProtectedSupports(UWorld& World);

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
