#pragma once

#include "CoreMinimal.h"
#include "Inventory/GHMaterials.h"
#include "Planet/GHEnvironment.h"
#include "Planet/GHPlanetCatalog.h"
#include "Planet/GHPlanetFrame.h"
#include "Planet/GHPlanetGeneration.h"
#include "Planet/GHResourceRoutes.h"
#include "Planet/GHSurfaceSites.h"
#include "Settings/GHRuleDefaults.h"

struct FHitResult;
class AGHFallenRock;
class AGHHomeScene;
class UGHPlanetInstance;
class FGHSupportTest;

namespace GH::Planet
{
    struct FInitialTerrain;
    struct FFallenRock;
    enum class ESurfaceSource : uint8 { Natural, Geometry, Colored };

    // 区块键使用游戏轴序，每轴向下取整。格点坐标与块键不能直接相加。
    using FChunkKey = FIntVector;
    struct GALAXYHAVENGAMEPLAY_API FChunkBox
    {
        FChunkKey Min, Max;
        static TOptional<FChunkBox> Query(const FBox& BoundsM, double MarginM);
        static TOptional<FChunkBox> FromWorld(const FPlanetFrame& Frame, const FBox& BoundsCm, double MarginCm = 0.);
        void Visit(TFunctionRef<void(FChunkKey)> Visitor) const
        {
            for (int32 X = Min.X; X <= Max.X; ++X)
            for (int32 Y = Min.Y; Y <= Max.Y; ++Y)
            for (int32 Z = Min.Z; Z <= Max.Z; ++Z)
                Visitor(FChunkKey(X, Y, Z));
        }
    };

    // 全局格点闭区间，含共享边界和两侧法线邻点。
    struct GALAXYHAVENGAMEPLAY_API FChunkSamples
    {
        FChunkKey Key;
        FIntVector Min, Max;
        static TOptional<FChunkSamples> ForKey(FChunkKey InKey);
        static void ForPoint(FIntVector Point, TFunctionRef<void(FChunkKey)> Visit);
    };

    // 同一笔笔刷和断裂的最终格点。先构建本批网格，准备失败时不改写会话。
    struct FChunkEdit
    {
        TMap<FIntVector, float> Samples;
        TArray<FChunkKey> Keys;
        TConstArrayView<TSharedRef<const FFallenRock>> Rocks;
    };

    // 星心局部米。两个落点、服务站与星港共用台地，训练场沿资源星步道布置。
    struct FHomeLandmarks
    {
        FVector Plateau, Landing[2], Service, Port;
        FVector Training = FVector::ZeroVector, Pass = FVector::ZeroVector;
        FVector Mouth = FVector::ZeroVector, Mine = FVector::ZeroVector;

        // 家园也生成步道转角，但只有资源星在这里设置训练场。笔刷和坍塌采样共用此规则。
        bool InTrainingGround(EGHPlanetRole Role, FVector FromM, FVector ToM, double MarginM = 0.) const
        {
            if (Role != EGHPlanetRole::Resource) return false;
            const FVector Nearest = FromM == ToM ? FromM : FMath::ClosestPointOnSegment(Training, FromM, ToM);
            return FVector::DistSquared(Nearest, Training) <= FMath::Square(5. + MarginM);
        }

        FVector OrbitFocus() const { return Mouth.IsZero() ? Plateau : Mouth; }
    };
    enum class ETool : uint8 { Dig, Fill, Tunnel };

    // 网络传输档位。预览、填土避让、密度采样和服务端校验共用同一份参数快照。
    struct FTerrainBrush
    {
        ETool Tool;
        uint8 HalfMeters;
        static constexpr uint8 MinSteps = 2;
        static constexpr double ReachCm = Defaults::TerrainReach;
        static constexpr double DefaultStrengthPa = Defaults::TerrainStrength * 1.e6;
        static constexpr double MinRadiusCm = 10.;
        static constexpr double MaxRadiusCm = 600.;
        static constexpr double ProbeCm = 20.;
        int32 Revision = 0;
        double RangeCm = ReachCm;
        double StepCm = Defaults::TerrainStep;
        double BaseRadiusCm = Tool == ETool::Dig ? Defaults::TerrainDig :
            Tool == ETool::Fill ? Defaults::TerrainFill : Defaults::TerrainTunnel;
        double LengthM = Defaults::TerrainDepth;
        double StrengthPa = DefaultStrengthPa;
        int32 Harvest = Defaults::TerrainYield;
        bool bPaidFill = false;
        GALAXYHAVENGAMEPLAY_API void Tune(const UWorld* World);
        // 地形沿法线判断是地面还是洞壁。只改变切削方向，沿用同一档半径。
        GALAXYHAVENGAMEPLAY_API void FitSurface(const FHitResult& Hit, FVector Aim);
        GALAXYHAVENGAMEPLAY_API double CuttingRadiusCm() const;

        static constexpr uint8 DefaultSteps(ETool InTool) { return InTool == ETool::Tunnel ? 4 : 3; }
        constexpr FTerrainBrush(ETool InTool) : FTerrainBrush(InTool, DefaultSteps(InTool)) {}
        constexpr FTerrainBrush(ETool InTool, uint8 Steps) : Tool(InTool), HalfMeters(Steps) {}
        constexpr uint8 MaxSteps() const { return Tool == ETool::Tunnel ? 5 : 6; }
        constexpr bool IsValid() const
        {
            return Tool <= ETool::Tunnel && HalfMeters >= MinSteps && HalfMeters <= MaxSteps() &&
                BaseRadiusCm >= MinRadiusCm && BaseRadiusCm <= MaxRadiusCm && LengthM >= .5 && LengthM <= 15. &&
                Harvest >= 0 && Harvest <= 100 && StrengthPa >= 5.e4 && StrengthPa <= 1.e8;
        }
        constexpr double RadiusM() const { return RadiusCm() / 100.; }
        constexpr double RadiusCm() const
        {
            // F10 调整默认档的半径，滚轮只在此基础上增减，修改步长不移动默认档。
            return FMath::Clamp(BaseRadiusCm + (HalfMeters - DefaultSteps(Tool)) * StepCm, MinRadiusCm, MaxRadiusCm);
        }
    };

    // 暂存一次笔刷的局部变化。直接采挖才结算材料，坍塌在提交前单独试算。
    struct FBrushPlan
    {
        TMap<FIntVector, float> Samples;
        TArray<FIntVector> Cut;
        TMap<FIntVector, Inventory::EResource> Filled;
        Inventory::FAmounts Amounts{};
        double StrengthPa = FTerrainBrush::DefaultStrengthPa;
    };

    // 每个采样点代表一立方米岩石。离开家园时保留刚体姿态与速度。
    struct FFallenRock
    {
        static constexpr double DensityKgM3 = 2600;
        static constexpr int32 Side = 6;
        TArray<FIntVector> Cells;
        FIntVector Origin;
        FBox WorldBounds(const FTransform& Transform) const;

        // 局部命中点和半径使用厘米。成功但没有剩余碎块表示整块被钻掉。
        bool PlanChip(FVector LocalPoint, double Radius, TArray<TSharedRef<FFallenRock>>& Parts) const;

    private:
        friend class ::AGHFallenRock;
        friend class ::UGHPlanetInstance;
        friend class ::AGHHomeScene;
        mutable TOptional<FTransform> Pose;
        mutable FVector Velocity = FVector::ZeroVector;
        mutable FVector AngularVelocity = FVector::ZeroVector;
        mutable bool bSleeping = false;
    };

    // 星球局部坐标以米为单位。负值为岩土，正值为空气，零面为地表和洞壁。
    class GALAXYHAVENGAMEPLAY_API FHomeTerrain
    {
    public:
        // 在游戏线程验证完整描述，失败时不发布任何地形或会话状态。
        static TSharedPtr<FHomeTerrain> Create(const FGHPlanetGeneration& Generation);
        // 专服只移交通过现场验收的地形，失败不写描述。客户端按描述调用 Create。
        static TSharedPtr<FHomeTerrain> SelectPlanet(const UWorld& World, const FString& PlanetId,
            int32 DiameterM, uint32 TerrainSeed, const FString& TemplateId, FGHPlanetGeneration& OutGeneration);
        double Density(FIntVector Point) const;
        // 星心局部米制坐标。空心碰撞网格无法识别完全埋入地形的物体。
        bool IsSolid(FVector LocalM) const;
        Inventory::EResource MaterialAt(FIntVector Point) const;
        Inventory::EResource SurfaceMaterial(FVector Point, FVector Normal) const;
        Inventory::EResource FillAt(FIntVector Point) const;
        FBrushPlan PlanBrush(FTerrainBrush Brush, FVector Point, FVector Direction, int32 SoilAvailable) const;
        TArray<FChunkKey> CommitBrush(const FBrushPlan& Plan, TSet<FIntVector>& Changed,
            TFunctionRef<bool(const FChunkEdit&)> Prepare = [](const FChunkEdit&) { return true; });
        // 高程与可选环境共用一次球网插值和河段查询。
        double SurfaceHeight(FVector Direction, FEnvironment* OutEnvironment = nullptr) const;
        TConstArrayView<FWaterReach> WaterReaches() const;
        // 复用气候球网。只提供天然地表的局部米制顶点和拓扑，不读取施工或驻留状态。
        void SampleSurfaceGrid(TArray<FVector>& PointsM, TArray<FIntVector>& Faces) const;
        FEnvironment Environment(FVector Direction) const;
        TConstArrayView<FTree> Trees() const;
        bool TreeRemoved(int32 Id) const { return RemovedTrees.Contains(Id); }
        int32 TreeWood() const;
        uint32 DecorationSeed() const;
        uint32 WildlifeSeed() const;
        TArray<FSurfaceSite> BuildSurfaceSites() const;
        uint32 EnvironmentCRC() const;
        double Radius() const;
        double OuterRadius() const;
        const FHomeLandmarks& Landmarks() const;
        TConstArrayView<FVector> ApproachTrail() const;
        TConstArrayView<FResourceRoute> Routes() const;
        bool IsReserved(FVector LocalPointM) const;
        uint32 MaterialCRC() const;
        uint32 LandmarkCRC() const;
        static constexpr int32 ChunkSize = 24;
        static constexpr int32 ChunkHalo = 1;
        static FBox ChunkBoundsM(FChunkKey Key)
        {
            const FVector Min = FVector(Key) * ChunkSize;
            return FBox(Min, Min + FVector(ChunkSize));
        }
        static bool IntersectsChunk(const FPlanetFrame& Frame, FChunkKey Key, const FBox& WorldBounds);
        static constexpr double TunnelLength = Defaults::TerrainDepth;
        bool MayHaveSurface(const FChunkSamples& Samples) const;
        // 天然数据始终共享。现场构网只复制密度变化，后台着色还需复制回填材料。
        FHomeTerrain GeometrySnapshot(ESurfaceSource Source) const;
        bool IsEdited(FChunkKey Key) const { return EditedChunks.Contains(Key); }
        uint32 RegionEditsCRC(const TSet<FChunkKey>& Keys, uint32 CRC) const;
        const TArray<TSharedRef<const FFallenRock>>& Rocks() const { return Fallen; }
        // 调用方验证权限和射线。只返回采样值发生变化的区块及其共享边界。
        TArray<FIntVector> Apply(FTerrainBrush Brush, FVector Point, FVector Direction, TSet<FIntVector>* Changed = nullptr);
        const TMap<FIntVector, float>& GetChanges() const { return Changes; }
#if WITH_DEV_AUTOMATION_TESTS
        TArray<FIntVector> ApplyDelta(const TMap<FIntVector, float>& Samples,
            const TMap<FIntVector, Inventory::EResource>& Fills = {});
        TArray<FIntVector> ReplaceSnapshot(const TMap<FIntVector, float>& Samples,
            const TMap<FIntVector, Inventory::EResource>& Fills);
#endif

    private:
        static TArray<FChunkKey> AffectedChunks(const TMap<FIntVector, float>& Samples);
        void SetSample(FIntVector Point, TOptional<float> Value);
        void StoreSamples(const TMap<FIntVector, float>& Samples,
            const TMap<FIntVector, Inventory::EResource>& Fills);
        TArray<TSharedRef<const FFallenRock>> PlanCollapse(const FBrushPlan& Plan) const;
        friend class ::FGHSupportTest;
        friend class ::UGHPlanetInstance;
        TArray<TSharedRef<const FFallenRock>> Fallen;
        TSet<int32> RemovedTrees;
        explicit FHomeTerrain(TSharedRef<const FInitialTerrain> InInitial) : Initial(MoveTemp(InInitial)) {}
        // 后台网格任务复制会话快照，共享不可变的天然地形。
        TSharedRef<const FInitialTerrain> Initial;
        TMap<FIntVector, float> Changes;
        TMap<FIntVector, Inventory::EResource> Placed;
        // 一个格点只保留一个权威值。索引覆盖所有共享该点或用它计算法线的区块。
        TMap<FChunkKey, TSet<FIntVector>> EditedChunks;
        double EditedRadiusM = 0;
    };
}
