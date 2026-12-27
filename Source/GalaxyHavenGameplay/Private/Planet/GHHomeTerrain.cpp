#include "Planet/GHHomeTerrain.h"
#include "Planet/GHHomeScene.h"
#include "Debug/GHDebug.h"
#include "Engine/HitResult.h"
#include "Engine/World.h"
#include <gametools/voxel/components.hpp>

THIRD_PARTY_INCLUDES_START
#include <FastNoiseLite.h>
THIRD_PARTY_INCLUDES_END

namespace GH::Planet
{
    bool FFallenRock::PlanChip(FVector LocalPoint, double Radius, TArray<TSharedRef<FFallenRock>>& Parts) const
    {
        if (LocalPoint.ContainsNaN() || !FMath::IsFinite(Radius) || Radius <= 0.) return false;
        namespace V = gametools::voxel;
        // 整块最多 6³ 格。命中按一米立方体判断，连通性使用完整的剩余形状。
        constexpr int32 Volume = Side * Side * Side;
        V::MaterialId Remaining[Volume]{};
        const auto Index = [](FIntVector P) { return P.X + Side * (P.Y + Side * P.Z); };
        bool bCut = false;
        for (const auto& Cell : Cells)
        {
            const FIntVector P = Cell - Origin;
            if (P.GetMin() < 0 || P.GetMax() >= Side) return false;
            const auto Box = FBox::BuildAABB(FVector(P) * 100., FVector(50.));
            if (Box.ComputeSquaredDistanceToPoint(LocalPoint) <= Radius * Radius) bCut = true;
            else Remaining[Index(P)] = 1;
        }
        if (!bCut) return false;

        const auto Groups = V::label_components({{}, {Side, Side, Side}}, Remaining, V::RegionCoverage::Complete);
        if (Groups.status != V::ComponentStatus::Success) return false;

        // 标签按线性下标编号，碎块仍按原数组中首个存活格的顺序生成。
        FFallenRock* ByLabel[Volume + 1]{};
        Parts.Reserve(int32(Groups.sizes.size()));
        for (const auto& Cell : Cells)
        {
            const auto Label = Groups.labels[Index(Cell - Origin)];
            if (!Label) continue;
            auto*& Part = ByLabel[Label];
            if (!Part)
            {
                Part = &Parts.Add_GetRef(MakeShared<FFallenRock>()).Get();
                Part->Cells.Reserve(int32(Groups.sizes[Label - 1]));
                Part->Origin = Cell;
            }
            Part->Cells.Add(Cell);
            Part->Origin = Part->Origin.ComponentMin(Cell);
        }
        return true;
    }

    FBox FHomeTerrain::ChunkBounds(FVector Center, FIntVector Key)
    {
        constexpr double Size = ChunkSize * 100.;
        const FVector Min = Center + FVector(Key)*Size;
        return FBox(Min,Min+FVector(Size));
    }

    bool FHomeTerrain::IntersectsChunk(FVector Center, FIntVector Key, const FBox& WorldBounds)
    {
        if (!WorldBounds.IsValid || WorldBounds.ContainsNaN() || Center.ContainsNaN() ||
            WorldBounds.GetSize().GetMin() < 0.) return false;
        return WorldBounds.Intersect(ChunkBounds(Center,Key));
    }

    void FTerrainBrush::Tune(const UWorld* World)
    {
        const auto* Store = World ? World->GetSubsystem<UGHDebugTuning>() : nullptr;
        if (!Store)
        {
            *this = FTerrainBrush(Tool, HalfMeters);
            return;
        }
        using P = EGHParam;
        Revision = Store->Revision(P::TerrainReach);
        RangeCm = Store->Get(P::TerrainReach);
        StepCm = Store->Get(P::TerrainStep);
        const auto Radius = Tool == ETool::Dig ? P::TerrainDig : Tool == ETool::Fill ? P::TerrainFill : P::TerrainTunnel;
        BaseRadiusCm = Store->Get(Radius);
        LengthM = Store->Get(P::TerrainDepth);
        StrengthPa = Store->Get(P::TerrainStrength) * 1.e6;
        Harvest = int32(Store->Get(P::TerrainYield));
    }

    void FTerrainBrush::FitSurface(const FHitResult& Hit, FVector Aim)
    {
        if (Tool != ETool::Dig) return;
        const FVector Up = (Hit.ImpactPoint - HomeCenter).GetSafeNormal();
        if (Hit.ImpactNormal.Dot(Up) >= .6 || Aim.Dot(Hit.ImpactNormal) > -.45) return;
        const double Radius = RadiusCm();
        Tool = ETool::Tunnel;
        BaseRadiusCm = Radius;
        HalfMeters = DefaultSteps(Tool);
    }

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

    Inventory::EResource FHomeTerrain::FillAt(FIntVector Point) const
    {
        const auto* Value = Placed.Find(Point);
        return Value ? *Value : Inventory::ResourceCount;
    }

    Inventory::EResource FHomeTerrain::MaterialAt(FIntVector Point) const
    {
        using namespace Inventory;
        if (Density(Point) >= 0) return ResourceCount;
        if (const auto* Value = Placed.Find(Point)) return *Value;
        const FVector P(Point);
        const double Depth = RadiusM + SurfaceHeight(P.GetSafeNormal()) - P.Size();
        if (Depth <= 2) return Soil;
        // 沿用地表种子，用不同偏移的连续噪声生成矿脉。回填点不再查询天然矿层。
        if (NoiseAt(P + FVector(127, 41, -83), 7) > .47) return IronOre;
        if (NoiseAt(P + FVector(-61, 193, 27), 6) > .48) return CopperOre;
        return Stone;
    }

    Inventory::EResource FHomeTerrain::SurfaceMaterial(FVector Point, FVector Normal) const
    {
        // 命中提示和矿脉着色使用同一个实体侧采样点。实际采集逐点结算。
        const auto P = Point - Normal * .8;
        return MaterialAt(FIntVector(FMath::RoundToInt(P.X), FMath::RoundToInt(P.Y), FMath::RoundToInt(P.Z)));
    }

    FBrushPlan FHomeTerrain::PlanBrush(FTerrainBrush Settings, FVector Point, FVector Direction, int32 SoilAvailable) const
    {
        using namespace Inventory;
        FBrushPlan Plan;
        if (!Settings.IsValid() || Point.ContainsNaN() || Direction.ContainsNaN() || Point.GetAbsMax() > 1.e6) return {};
        const ETool Tool = Settings.Tool;
        const double BrushRadius = Settings.RadiusM();
        if (Tool == ETool::Tunnel && !Direction.Normalize()) return {};
        Plan.StrengthPa = Settings.StrengthPa;
        const FVector End = Tool == ETool::Tunnel ? Point + Direction * Settings.LengthM : Point;
        // 给零面外侧多留一格以上的插值带。球刷是长度为零的胶囊。
        const double Band = BrushRadius + 1.75;
        const auto Floor = [](FVector V)
        {
            return FIntVector(FMath::FloorToInt(V.X), FMath::FloorToInt(V.Y), FMath::FloorToInt(V.Z));
        };
        const auto Lo = Floor(Point.ComponentMin(End) - FVector(Band));
        const auto Hi = Floor(Point.ComponentMax(End) + FVector(Band));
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
            const float Value = float(Next);
            Plan.Samples.Add(Key, Value);
            // 只给实体与空气之间的变化计价，插值带和失去支撑的岩块不产出材料。
            if (Old < 0 && Value >= 0)
            {
                Plan.Cut.Add(Key);
                Plan.Amounts[MaterialAt(Key)] += Settings.Harvest;
            }
            else if (Old >= 0 && Value < 0)
            {
                const auto Item = SoilAvailable > 0 ? Soil : Stone;
                if (Item == Soil) --SoilAvailable;
                Plan.Filled.Add(Key, Item);
                --Plan.Amounts[Item];
            }
        }
        return Plan;
    }

    TArray<FIntVector> FHomeTerrain::Apply(FTerrainBrush Brush, FVector Point, FVector Direction, TSet<FIntVector>* Changed)
    {
        TSet<FIntVector> Local;
        return CommitBrush(PlanBrush(Brush, Point, Direction, MAX_int32), Changed ? *Changed : Local);
    }

    TArray<FIntVector> FHomeTerrain::CommitBrush(const FBrushPlan& Plan, TSet<FIntVector>& Points)
    {
        Points.Reset();
        for (const auto& [Key, Value] : Plan.Samples)
        {
            Changes.Add(Key, Value);
            Points.Add(Key);
        }
        if (Points.IsEmpty()) return {};
        for (const auto& P : Plan.Cut) Placed.Remove(P);
        Placed.Append(Plan.Filled);
        const int32 OldCount = Fallen.Num();
        if (!Plan.Cut.IsEmpty()) Collapse(Plan.Cut, Plan.StrengthPa);

        // 断裂可能影响笔刷范围之外的采样，必须随本次施工一起同步。
        for (int32 I = OldCount; I < Fallen.Num(); ++I)
        {
            for (const auto& Cell : Fallen[I]->Cells) Placed.Remove(Cell);
            Points.Append(Fallen[I]->Cells);
        }
        return MarkChunks(Points);
    }

    TArray<FIntVector> FHomeTerrain::ApplyDelta(const TMap<FIntVector, float>& Samples,
        const TMap<FIntVector, Inventory::EResource>& Fills)
    {
        TSet<FIntVector> Points;
        for (const auto& [Key, Value] : Samples)
        {
            Changes.Add(Key, Value);
            if (const auto* Item = Fills.Find(Key)) Placed.Add(Key, *Item);
            else Placed.Remove(Key);
            Points.Add(Key);
        }
        return MarkChunks(Points);
    }

    TArray<FIntVector> FHomeTerrain::MarkChunks(const TSet<FIntVector>& Points)
    {
        // 一批增量可能横跨星球。只更新采样点邻域，包含共享边界和法线差分所需的一格。
        const auto Chunk = [](FIntVector P)
        {
            return FIntVector(FMath::FloorToInt(double(P.X) / ChunkSize),
                FMath::FloorToInt(double(P.Y) / ChunkSize), FMath::FloorToInt(double(P.Z) / ChunkSize));
        };
        TSet<FIntVector> Dirty;
        for (const auto& Point : Points)
        {
            const auto First = Chunk(Point - FIntVector(2));
            const auto Last = Chunk(Point + FIntVector(1));
            for (int32 Z = First.Z; Z <= Last.Z; ++Z)
            for (int32 Y = First.Y; Y <= Last.Y; ++Y)
            for (int32 X = First.X; X <= Last.X; ++X)
                Dirty.Add(FIntVector(X,Y,Z));
        }
        EditedChunks.Append(Dirty);
        return Dirty.Array();
    }
}
