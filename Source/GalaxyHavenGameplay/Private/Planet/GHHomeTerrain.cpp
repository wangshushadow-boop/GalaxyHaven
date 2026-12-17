#include "Planet/GHHomeTerrain.h"

THIRD_PARTY_INCLUDES_START
#include <FastNoiseLite.h>
THIRD_PARTY_INCLUDES_END

namespace GH::Planet
{
    FHomeTerrain::FHomeTerrain(uint32 Seed, int32 DiameterM)
        : Noise(MakeShared<FastNoiseLite>(static_cast<int32>(Seed))), RadiusM(DiameterM * .5)
    {
        Noise->SetFrequency(1.f);
        Noise->SetNoiseType(FastNoiseLite::NoiseType_OpenSimplex2S);
    }

    FHomeTerrain::~FHomeTerrain() = default;

    double FHomeTerrain::NoiseAt(FVector P, double Scale) const
    {
        return Noise->GetNoise(float(P.X / Scale), float(P.Y / Scale), float(P.Z / Scale));
    }

    double FHomeTerrain::SurfaceHeight(FVector Direction) const
    {
        // 同一条射线上使用相同的地貌，避免极点和经度接缝。
        const FVector P = Direction * RadiusM;
        const double Region = NoiseAt(P, 72);
        const double Mountain = FMath::SmoothStep(.02, .53, Region);
        const double Ridge = 1.0 - FMath::Abs(NoiseAt(P, 31));
        const double Detail = 1.7 * NoiseAt(P, 12) + .65 * NoiseAt(P, 5);
        return FMath::Clamp(Region * 8 + Mountain * (10 * Ridge * Ridge + Detail)
            + .65 * NoiseAt(P, 24), -MaxRelief, MaxRelief);
    }

    double FHomeTerrain::NaturalDensity(FVector P) const
    {
        const double R = P.Size();
        const double Depth = RadiusM - R;
        if (Depth < -MaxRelief || Depth > 45 || R == 0) return -Depth;

        double Rock = -Depth - SurfaceHeight(P / R);
        // 两条穿过浅层岩石的弯曲通道。半径和偏移随种子变化，洞口由与地表的交线形成。
        const auto Tunnel = [&](double X, double Y, double Z)
        {
            if (X * X + Z * Z > 196) return -5.0;
            const double Offset = 3 * NoiseAt(FVector(Y, 25, 3), 23);
            return 6.5 + 2 * NoiseAt(P, 10) - FMath::Sqrt(X * X + FMath::Square(Z + Offset));
        };
        Rock = FMath::Max(Rock, Tunnel(P.X - .84 * RadiusM, P.Y, P.Z - 10));
        return FMath::Max(Rock, Tunnel(P.Z + .74 * RadiusM, P.X, P.Y + 20));
    }

    double FHomeTerrain::Density(FIntVector Point) const
    {
        if (const float* Value = Changes.Find(Point)) return *Value;
        return NaturalDensity(FVector(Point));
    }

    TArray<FIntVector> FHomeTerrain::Chunks() const
    {
        // 初始地貌只在外壳和浅层洞穴内有零面。深层隧道与地表外的填土按需追加。
        TSet<FIntVector> Keys = EditedChunks;
        const int32 N = FMath::CeilToInt((RadiusM + MaxRelief) / ChunkSize);
        const double Padding = FMath::Sqrt(3.0) * ChunkSize * .5;
        for (int32 Z = -N; Z < N; ++Z)
        for (int32 Y = -N; Y < N; ++Y)
        for (int32 X = -N; X < N; ++X)
        {
            const double R = FVector(X + .5, Y + .5, Z + .5).Size() * ChunkSize;
            if (R <= RadiusM + MaxRelief + Padding && R >= RadiusM - 45 - Padding)
                Keys.Add(FIntVector(X, Y, Z));
        }
        return Keys.Array();
    }

    TArray<FIntVector> FHomeTerrain::Apply(ETool Tool, FVector Point, FVector Direction)
    {
        if (Point.ContainsNaN() || Direction.ContainsNaN() || Point.GetAbsMax() > 1.e6 ||
            (Tool != ETool::Dig && Tool != ETool::Fill && Tool != ETool::Tunnel)) return {};
        if (Tool == ETool::Tunnel && !Direction.Normalize()) return {};
        const FVector End = Tool == ETool::Tunnel ? Point + Direction * TunnelLength : Point;
        // 给零面外侧多留一格以上的插值带。球刷是长度为零的胶囊。
        constexpr double Band = BrushRadius + 1.75;
        const auto Floor = [](FVector V)
        {
            return FIntVector(FMath::FloorToInt(V.X), FMath::FloorToInt(V.Y), FMath::FloorToInt(V.Z));
        };
        const auto Lo = Floor(Point.ComponentMin(End) - FVector(Band));
        const auto Hi = Floor(Point.ComponentMax(End) + FVector(Band));
        FBox Bounds(ForceInit);
        TArray<FIntVector> Cut;
        for (int32 Z = Lo.Z; Z <= Hi.Z; ++Z)
        for (int32 Y = Lo.Y; Y <= Hi.Y; ++Y)
        for (int32 X = Lo.X; X <= Hi.X; ++X)
        {
            const FIntVector Key(X, Y, Z);
            const FVector P(Key);
            const double Distance = FMath::PointDistToSegment(P, Point, End);
            if (Distance > Band) continue;
            const double Old = Density(Key);
            const double Brush = Distance - BrushRadius;
            const double Next = Tool == ETool::Fill ? FMath::Min(Old, Brush) : FMath::Max(Old, -Brush);
            if (FMath::IsNearlyEqual(Old, Next, 1.e-6)) continue;
            Changes.Add(Key, float(Next));
            if (Old < 0 && Next >= 0) Cut.Add(Key);
            Bounds += P;
        }
        if (!Bounds.IsValid) return {};
        const int32 OldCount = Fallen.Num();
        if (!Cut.IsEmpty()) Collapse(Cut);

        // 按各自的范围更新，避免斜跨多块的岩层重建中间无关的地形。
        TSet<FIntVector> Dirty;
        const auto Include = [&](const FBox& Region)
        {
            // 边界采样同时影响相邻区块的三角形及法线。负坐标必须向下取整。
            const auto First = Floor((Region.Min - FVector(2)) / ChunkSize);
            const auto Last = Floor((Region.Max + FVector(1)) / ChunkSize);
            for (int32 Z = First.Z; Z <= Last.Z; ++Z)
            for (int32 Y = First.Y; Y <= Last.Y; ++Y)
            for (int32 X = First.X; X <= Last.X; ++X)
                Dirty.Add(FIntVector(X,Y,Z));
        };
        Include(Bounds);
        for (int32 I = OldCount; I < Fallen.Num(); ++I)
        {
            FBox Region(ForceInit);
            for (const auto& P : Fallen[I]->Cells) Region += FVector(P);
            Include(Region);
        }
        EditedChunks.Append(Dirty);
        return Dirty.Array();
    }
}
