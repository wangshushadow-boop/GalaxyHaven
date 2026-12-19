#pragma once

#include "CoreMinimal.h"
#include "Inventory/GHMaterials.h"

class FastNoiseLite;
class AGHFallenRock;
class FGHSupportTest;

namespace GH::Planet
{
    enum class ETool : uint8 { Dig, Fill, Tunnel };

    // 默认半米一档。预览、填土避让、密度采样和服务端校验使用同一份工具参数。
    struct FTerrainBrush
    {
        ETool Tool;
        uint8 HalfMeters;
        static constexpr uint8 MinSteps = 2;
        static constexpr double ReachCm = 1200.;
        static constexpr double ProbeCm = 20.;
        int32 Revision = 0;
        double RangeCm = ReachCm;
        double StepCm = 50.;
        double FixedRadiusCm = 0.;
        double LengthM = 5.;
        double StrengthPa = 4.e6;
        int32 Harvest = 1;
        GALAXYHAVENGAMEPLAY_API void Tune(const UWorld* World);

        constexpr FTerrainBrush(ETool InTool) : Tool(InTool), HalfMeters(InTool == ETool::Tunnel ? 4 : 3) {}
        constexpr FTerrainBrush(ETool InTool, uint8 Steps) : Tool(InTool), HalfMeters(Steps) {}
        constexpr uint8 MaxSteps() const { return Tool == ETool::Tunnel ? 5 : 6; }
        constexpr bool IsValid() const
        {
            return Tool <= ETool::Tunnel && HalfMeters >= MinSteps && HalfMeters <= MaxSteps() &&
                RadiusCm() >= 10. && RadiusCm() <= 600. && LengthM >= .5 && LengthM <= 15. &&
                Harvest >= 0 && Harvest <= 100 && StrengthPa >= 5.e4 && StrengthPa <= 1.e8;
        }
        constexpr double RadiusM() const { return RadiusCm() / 100.; }
        constexpr double RadiusCm() const { return FixedRadiusCm > 0. ? FixedRadiusCm : HalfMeters * StepCm; }
    };

    // 暂存一次笔刷的局部变化，库存结算成功后才写入地形和计算坍塌。
    struct FBrushPlan
    {
        TMap<FIntVector, float> Samples;
        TArray<FIntVector> Cut;
        TMap<FIntVector, Inventory::EResource> Filled;
        Inventory::FAmounts Amounts{};
        double StrengthPa = 4.e6;
    };

    // 每个采样点代表一立方米岩石。离开家园时保留刚体姿态与速度。
    struct FFallenRock
    {
        static constexpr double DensityKgM3 = 2600;
        static constexpr int32 Side = 6;
        TArray<FIntVector> Cells;
        FIntVector Origin;

    private:
        friend class ::AGHFallenRock;
        mutable TOptional<FTransform> Pose;
        mutable FVector Velocity = FVector::ZeroVector;
        mutable FVector AngularVelocity = FVector::ZeroVector;
    };

    // 星球局部坐标以米为单位。负值为岩土，正值为空气，零面为地表和洞壁。
    class GALAXYHAVENGAMEPLAY_API FHomeTerrain
    {
    public:
        // 影响初始地形、采样或网格生成的改动必须同步更新版本。
        static constexpr int32 GeneratorVersion = 2;
        FHomeTerrain(uint32 Seed, int32 DiameterM);
        ~FHomeTerrain();
        double Density(FIntVector Point) const;
        Inventory::EResource MaterialAt(FIntVector Point) const;
        Inventory::EResource SurfaceMaterial(FVector Point, FVector Normal) const;
        Inventory::EResource FillAt(FIntVector Point) const;
        FBrushPlan PlanBrush(FTerrainBrush Brush, FVector Point, FVector Direction, int32 SoilAvailable) const;
        TArray<FIntVector> CommitBrush(const FBrushPlan& Plan, TSet<FIntVector>& Changed);
        double SurfaceHeight(FVector Direction) const;
        double Radius() const { return RadiusM; }
        static constexpr double MaxRelief = 16.0;
        static constexpr int32 ChunkSize = 24;
        static constexpr double TunnelLength = 5.0;
        TArray<FIntVector> Chunks() const;
        const TArray<TSharedRef<const FFallenRock>>& Rocks() const { return Fallen; }
        // 调用方验证权限和射线。只返回采样值发生变化的区块及其共享边界。
        TArray<FIntVector> Apply(FTerrainBrush Brush, FVector Point, FVector Direction, TSet<FIntVector>* Changed = nullptr);
        const TMap<FIntVector, float>& GetChanges() const { return Changes; }
        // 客户端直接写入权威密度，不重复执行笔刷和承重判定。
        TArray<FIntVector> ApplyDelta(const TMap<FIntVector, float>& Samples,
            const TMap<FIntVector, Inventory::EResource>& Fills = {});

    private:
        TArray<FIntVector> MarkChunks(const TSet<FIntVector>& Points);
        void Collapse(const TArray<FIntVector>& Cut, double StrengthPa = 4.e6);
        friend class ::FGHSupportTest;
        TArray<TSharedRef<const FFallenRock>> Fallen;
        double NoiseAt(FVector P, double Scale) const;
        double NaturalDensity(FVector P) const;
        TSharedPtr<FastNoiseLite> Noise;
        TMap<FIntVector, float> Changes;
        TMap<FIntVector, Inventory::EResource> Placed;
        TSet<FIntVector> EditedChunks;
        double RadiusM;
    };
}
