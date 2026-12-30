#include "Planet/GHHomeTerrain.h"
#include "Planet/GHPlanetSpace.h"
#include "Planet/GHPlanetCatalog.h"
#include "Planet/GHHomeScene.h"
#include "Debug/GHDebug.h"
#include "Engine/HitResult.h"
#include "Components/PrimitiveComponent.h"
#include "Engine/World.h"
#include "Misc/Crc.h"
#include <gametools/terrain/field.hpp>
#include <gametools/voxel/chunk.hpp>
#include <gametools/voxel/components.hpp>

namespace GH::Planet
{
    FBox FFallenRock::WorldBounds(const FTransform& Transform) const
    {
        FBox Local(ForceInit);
        for (const auto& Cell : Cells) Local += FVector(Cell - Origin) * 100.;
        return Local.ExpandBy(50.).TransformBy(Transform);
    }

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

    bool FHomeTerrain::IntersectsChunk(const FPlanetFrame& Frame, FChunkKey Key, const FBox& WorldBounds)
    {
        if (!WorldBounds.IsValid || WorldBounds.ContainsNaN() || Frame.CenterCm.ContainsNaN() ||
            WorldBounds.GetSize().GetMin() < 0.) return false;
        return WorldBounds.Intersect(Frame.ToWorld(ChunkBoundsM(Key)));
    }

    void FTerrainBrush::Tune(const UWorld* World)
    {
        const auto* Store = World ? World->GetSubsystem<UGHDebugTuning>() : nullptr;
        if (!Store) *this = FTerrainBrush(Tool, HalfMeters);
        bPaidFill = World && Role(*World) == EGHPlanetRole::Home;
        if (!Store) return;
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
        const auto* Body = Hit.GetComponent();
        if (!Body) return;
        const FVector Up = FrameFor(Body->GetWorld()).UpAt(Hit.ImpactPoint);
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
                // 调高天然采集倍率也不能靠反复挖取回填格复制材料。
                const int32 Yield = Settings.bPaidFill && Placed.Contains(Key) ? FMath::Min(1, Settings.Harvest) : Settings.Harvest;
                Plan.Amounts[MaterialAt(Key)] += Yield;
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

    TArray<FChunkKey> FHomeTerrain::CommitBrush(const FBrushPlan& Plan, TSet<FIntVector>& Points,
        TFunctionRef<bool(const FChunkEdit&)> Prepare)
    {
        Points.Reset();
        if (Plan.Samples.IsEmpty()) return {};
        auto Parts = PlanCollapse(Plan);
        FChunkEdit Edit;
        Edit.Samples = Plan.Samples;
        // 断裂可以超出笔刷范围。脱落格点最后覆盖，构网和提交共用这份结果。
        Edit.Rocks = Parts;
        for (const auto& Part : Parts)
            for (const auto& Cell : Part->Cells) Edit.Samples.Add(Cell, .5f);
        Edit.Keys = AffectedChunks(Edit.Samples);
        if (!Prepare(Edit)) return {};

        for (const auto& P : Plan.Cut) Placed.Remove(P);
        Placed.Append(Plan.Filled);
        for (const auto& Part : Parts)
            for (const auto& Cell : Part->Cells) Placed.Remove(Cell);
        const auto Natural = GeometrySnapshot(ESurfaceSource::Natural);
        for (const auto& [Key, Value] : Edit.Samples)
        {
            // 回填材料即使密度相同也要保留。没有覆盖材料且已恢复天然密度的点可直接删除。
            if (Changes.Contains(Key) && !Placed.Contains(Key) && Value == float(Natural.Density(Key)))
                SetSample(Key, {});
            else SetSample(Key, Value);
            Points.Add(Key);
        }
        Fallen.Append(MoveTemp(Parts));
        return MoveTemp(Edit.Keys);
    }

    void FHomeTerrain::SetSample(FIntVector Point, TOptional<float> Value)
    {
        if (Value)
        {
            if (!Changes.Contains(Point))
                FChunkSamples::ForPoint(Point, [&](FChunkKey Key) { EditedChunks.FindOrAdd(Key).Add(Point); });
            Changes.Add(Point, *Value);
            EditedRadiusM = FMath::Max(EditedRadiusM, FVector(Point).Size());
        }
        else if (Changes.Remove(Point))
        {
            Placed.Remove(Point);
            FChunkSamples::ForPoint(Point, [&](FChunkKey Key)
            {
                auto& Points = EditedChunks.FindChecked(Key);
                Points.Remove(Point);
                if (Points.IsEmpty()) EditedChunks.Remove(Key);
            });
            if (Changes.IsEmpty()) EditedRadiusM = 0.;
        }
    }

    void FHomeTerrain::StoreSamples(const TMap<FIntVector, float>& Samples,
        const TMap<FIntVector, Inventory::EResource>& Fills)
    {
        for (const auto& [Key, Value] : Samples)
        {
            SetSample(Key, Value);
            if (const auto* Item = Fills.Find(Key)) Placed.Add(Key, *Item);
            else Placed.Remove(Key);
        }
    }

#if WITH_DEV_AUTOMATION_TESTS
    TArray<FIntVector> FHomeTerrain::ApplyDelta(const TMap<FIntVector, float>& Samples,
        const TMap<FIntVector, Inventory::EResource>& Fills)
    {
        StoreSamples(Samples, Fills);
        return AffectedChunks(Samples);
    }

    TArray<FIntVector> FHomeTerrain::ReplaceSnapshot(const TMap<FIntVector, float>& Samples,
        const TMap<FIntVector, Inventory::EResource>& Fills)
    {
        TSet<FIntVector> Dirty;
        for (const auto& Pair : EditedChunks) Dirty.Add(Pair.Key);
        EditedChunks.Reset();
        EditedRadiusM = 0.;
        Changes.Reset();
        Placed.Reset();
        Dirty.Append(ApplyDelta(Samples, Fills));
        return SortedChunks(Dirty);
    }
#endif

    void FChunkSamples::ForPoint(FIntVector P, TFunctionRef<void(FChunkKey)> Visit)
    {
        const auto Range = gametools::voxel::chunks_for_sample({P.X, P.Y, P.Z},
            FHomeTerrain::ChunkSize, FHomeTerrain::ChunkHalo);
        check(Range.has_value());
        for (int32 Z = int32(Range->min[2]); Z <= Range->max[2]; ++Z)
        for (int32 Y = int32(Range->min[1]); Y <= Range->max[1]; ++Y)
        for (int32 X = int32(Range->min[0]); X <= Range->max[0]; ++X)
            Visit(FChunkKey(X, Y, Z));
    }

    uint32 FHomeTerrain::RegionEditsCRC(const TSet<FChunkKey>& Keys, uint32 CRC) const
    {
        // 已安装网格已覆盖密度变化。额外核对区域内（含共享边界）的回填格点和材料。
        if (Placed.IsEmpty()) return CRC;
        TSet<FIntVector> Points;
        for (const auto Key : Keys)
            if (const auto* Local = EditedChunks.Find(Key))
                for (const auto Point : *Local)
                    if (Placed.Contains(Point)) Points.Add(Point);
        for (const auto& P : SortedChunks(Points))
        {
            const auto Material = Placed.FindChecked(P);
            CRC = FCrc::MemCrc32(&P, sizeof(P), CRC);
            CRC = FCrc::MemCrc32(&Material, sizeof(Material), CRC);
        }
        return CRC;
    }

    TArray<FChunkKey> FHomeTerrain::AffectedChunks(const TMap<FIntVector, float>& Samples)
    {
        // 一批增量可能横跨星球。只更新采样点邻域，包含共享边界和法线差分所需的一格。
        TSet<FChunkKey> Dirty;
        for (const auto& Pair : Samples)
            FChunkSamples::ForPoint(Pair.Key, [&](FChunkKey Key) { Dirty.Add(Key); });
        return SortedChunks(Dirty);
    }
}
