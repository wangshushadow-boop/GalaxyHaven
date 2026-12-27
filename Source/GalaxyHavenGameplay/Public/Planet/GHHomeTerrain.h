#pragma once

#include "CoreMinimal.h"
#include "Inventory/GHMaterials.h"
#include "Planet/GHEnvironment.h"
#include "Planet/GHPlanetGeneration.h"
#include "Planet/GHResourceRoutes.h"
#include "Settings/GHRuleDefaults.h"

struct FHitResult;
class AGHFallenRock;
class UGHHomeState;
class FGHSupportTest;

namespace GH::Planet
{
    struct FInitialTerrain;
    // 初始地标使用星心局部米制坐标。台地中心留给建造，两处落点靠近外沿。
    struct FHomeLandmarks
    {
        FVector Plateau, Landing[2], Pass, Mouth, Mine;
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
        GALAXYHAVENGAMEPLAY_API void Tune(const UWorld* World);
        // 地形沿法线判断是地面还是洞壁。只改变切削方向，沿用同一档半径。
        GALAXYHAVENGAMEPLAY_API void FitSurface(const FHitResult& Hit, FVector Aim);
        double CuttingRadiusCm() const { return FMath::Clamp(RadiusCm() * .4, 20., 100.); }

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

        // 局部命中点和半径使用厘米。成功但没有剩余碎块表示整块被钻掉。
        bool PlanChip(FVector LocalPoint, double Radius, TArray<TSharedRef<FFallenRock>>& Parts) const;

    private:
        friend class ::AGHFallenRock;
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
        // 专服在发布星图前筛选。客户端只调用 Create 重建获选结果。
        static TOptional<FGHPlanetGeneration> SelectPlanet(const UWorld& World, const FString& PlanetId,
            int32 DiameterM, uint32 TerrainSeed, const FString& TemplateId);
        double Density(FIntVector Point) const;
        Inventory::EResource MaterialAt(FIntVector Point) const;
        Inventory::EResource SurfaceMaterial(FVector Point, FVector Normal) const;
        Inventory::EResource FillAt(FIntVector Point) const;
        FBrushPlan PlanBrush(FTerrainBrush Brush, FVector Point, FVector Direction, int32 SoilAvailable) const;
        TArray<FIntVector> CommitBrush(const FBrushPlan& Plan, TSet<FIntVector>& Changed,
            TFunctionRef<bool(int32)> Prepare = [](int32) { return true; });
        double SurfaceHeight(FVector Direction) const;
        FEnvironment Environment(FVector Direction) const;
        TConstArrayView<FTree> Trees() const;
        bool TreeRemoved(int32 Id) const { return RemovedTrees.Contains(Id); }
        int32 TreeWood() const;
        uint32 DecorationSeed() const;
        uint32 EnvironmentCRC() const;
        double Radius() const;
        double OuterRadius() const;
        const FHomeLandmarks& Landmarks() const;
        TConstArrayView<FResourceRoute> Routes() const;
        bool IsReserved(FVector LocalPointM) const;
        uint32 MaterialCRC() const;
        uint32 LandmarkCRC() const;
        static constexpr int32 ChunkSize = 24;
        static FBox ChunkBounds(FVector Center, FIntVector Key);
        static bool IntersectsChunk(FVector Center, FIntVector Key, const FBox& WorldBounds);
        static constexpr double TunnelLength = Defaults::TerrainDepth;
        TArray<FIntVector> Chunks() const;
        const TArray<TSharedRef<const FFallenRock>>& Rocks() const { return Fallen; }
        // 调用方验证权限和射线。只返回采样值发生变化的区块及其共享边界。
        TArray<FIntVector> Apply(FTerrainBrush Brush, FVector Point, FVector Direction, TSet<FIntVector>* Changed = nullptr);
        const TMap<FIntVector, float>& GetChanges() const { return Changes; }
        // 客户端直接写入权威密度，不重复执行笔刷和承重判定。
        TArray<FIntVector> ApplyDelta(const TMap<FIntVector, float>& Samples,
            const TMap<FIntVector, Inventory::EResource>& Fills = {});
        // 客户端收齐并校验快照后整批替换。旧快照独有的区块也要恢复天然碰撞。
        TArray<FIntVector> ReplaceSnapshot(const TMap<FIntVector, float>& Samples,
            const TMap<FIntVector, Inventory::EResource>& Fills);

    private:
        TArray<FIntVector> MarkChunks(const TSet<FIntVector>& Points);
        TArray<TSharedRef<const FFallenRock>> PlanCollapse(const FBrushPlan& Plan) const;
        friend class ::FGHSupportTest;
        friend class ::UGHHomeState;
        TArray<TSharedRef<const FFallenRock>> Fallen;
        TSet<int32> RemovedTrees;
        explicit FHomeTerrain(TSharedRef<const FInitialTerrain> InInitial) : Initial(MoveTemp(InInitial)) {}
        // 后台网格任务复制会话快照，共享不可变的天然地形。
        TSharedRef<const FInitialTerrain> Initial;
        TMap<FIntVector, float> Changes;
        TMap<FIntVector, Inventory::EResource> Placed;
        TSet<FIntVector> EditedChunks;
        double EditedRadiusM = 0;
    };
}
