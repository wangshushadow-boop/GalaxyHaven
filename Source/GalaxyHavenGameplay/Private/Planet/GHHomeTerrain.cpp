#include "Planet/GHHomeTerrain.h"
#include "Planet/GHPlanetSpace.h"
#include "Planet/GHHomeScene.h"
#include "Debug/GHDebug.h"
#include "Engine/HitResult.h"
#include "Engine/World.h"
#include <gametools/terrain/field.hpp>
#include <gametools/voxel/components.hpp>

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

    Inventory::EResource FHomeTerrain::FillAt(FIntVector Point) const
    {
        const auto* Value = Placed.Find(Point);
        return Value ? *Value : Inventory::ResourceCount;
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
        namespace T = gametools::terrain;
        const FPointM Path[] = {ToPointM(Point), ToPointM(End)};
        const T::BrushRange Range{BrushRadius, BrushBandM};
        const auto Box = T::brush_bounds(Path, Range);
        if (!Box) return {};
        const FBox Bounds = FromBoundsM(Box->min, Box->max);
        const auto Operation = Tool == ETool::Fill ? T::Brush::Fill : T::Brush::Dig;
        const auto Floor = [](FVector V)
        {
            return FIntVector(FMath::FloorToInt(V.X), FMath::FloorToInt(V.Y), FMath::FloorToInt(V.Z));
        };
        const auto Lo = Floor(Bounds.Min);
        const auto Hi = Floor(Bounds.Max);
        for (int32 Z = Lo.Z; Z <= Hi.Z; ++Z)
        for (int32 Y = Lo.Y; Y <= Hi.Y; ++Y)
        for (int32 X = Lo.X; X <= Hi.X; ++X)
        {
            const FIntVector Key(X, Y, Z);
            const FVector P(Key);
            const auto Hit = T::closest_on_path(ToPointM(P), Path);
            if (!Hit) return {};
            const double Old = Density(Key);
            const auto Next = T::apply_brush(Old, Hit->distance, Range, Operation);
            if (!Next) return {};
            if (FMath::IsNearlyEqual(Old, *Next, 1.e-6)) continue;
            const float Value = float(*Next);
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

    TArray<FIntVector> FHomeTerrain::CommitBrush(const FBrushPlan& Plan, TSet<FIntVector>& Points,
        TFunctionRef<bool(int32)> Prepare)
    {
        Points.Reset();
        if (Plan.Samples.IsEmpty()) return {};
        auto Parts = PlanCollapse(Plan);
        if (!Prepare(Parts.Num())) return {};
        for (const auto& [Key, Value] : Plan.Samples)
        {
            Changes.Add(Key, Value);
            Points.Add(Key);
        }
        for (const auto& P : Plan.Cut) Placed.Remove(P);
        Placed.Append(Plan.Filled);

        // 断裂可能影响笔刷范围之外的采样，必须随本次施工一起同步。
        for (const auto& Part : Parts)
        for (const auto& Cell : Part->Cells)
        {
            Changes.Add(Cell, .5f);
            Placed.Remove(Cell);
            Points.Add(Cell);
        }
        Fallen.Append(MoveTemp(Parts));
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

    TArray<FIntVector> FHomeTerrain::ReplaceSnapshot(const TMap<FIntVector, float>& Samples,
        const TMap<FIntVector, Inventory::EResource>& Fills)
    {
        TSet<FIntVector> Dirty = MoveTemp(EditedChunks);
        EditedRadiusM = 0.;
        Changes.Reset();
        Placed.Reset();
        Dirty.Append(ApplyDelta(Samples, Fills));
        return SortedChunks(Dirty);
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
            EditedRadiusM = FMath::Max(EditedRadiusM, FVector(Point).Size());
            const auto First = Chunk(Point - FIntVector(2));
            const auto Last = Chunk(Point + FIntVector(1));
            for (int32 Z = First.Z; Z <= Last.Z; ++Z)
            for (int32 Y = First.Y; Y <= Last.Y; ++Y)
            for (int32 X = First.X; X <= Last.X; ++X)
                Dirty.Add(FIntVector(X,Y,Z));
        }
        EditedChunks.Append(Dirty);
        return SortedChunks(Dirty);
    }
}
