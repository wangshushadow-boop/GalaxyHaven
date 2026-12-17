#pragma once

#include "CoreMinimal.h"

class FastNoiseLite;
class AGHFallenRock;
class FGHSupportTest;

namespace GH::Planet
{
    enum class ETool : uint8 { Dig, Fill, Tunnel };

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
        FHomeTerrain(uint32 Seed, int32 DiameterM);
        ~FHomeTerrain();
        double Density(FIntVector Point) const;
        double SurfaceHeight(FVector Direction) const;
        double Radius() const { return RadiusM; }
        static constexpr double MaxRelief = 16.0;
        static constexpr int32 ChunkSize = 24;
        static constexpr double BrushRadius = 2.5;
        static constexpr double TunnelLength = 5.0;
        TArray<FIntVector> Chunks() const;
        const TArray<TSharedRef<const FFallenRock>>& Rocks() const { return Fallen; }
        // 调用方验证权限和射线。只返回采样值发生变化的区块及其共享边界。
        TArray<FIntVector> Apply(ETool Tool, FVector Point, FVector Direction);

    private:
        void Collapse(const TArray<FIntVector>& Cut);
        friend class ::FGHSupportTest;
        TArray<TSharedRef<const FFallenRock>> Fallen;
        double NoiseAt(FVector P, double Scale) const;
        double NaturalDensity(FVector P) const;
        TSharedPtr<FastNoiseLite> Noise;
        TMap<FIntVector, float> Changes;
        TSet<FIntVector> EditedChunks;
        double RadiusM;
    };
}
