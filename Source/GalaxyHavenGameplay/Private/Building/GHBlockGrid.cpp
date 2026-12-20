#include "Building/GHBlockGrid.h"
#include "Building/GHBlockGridInternal.h"
#include "Building/GHBlockMaterial.h"
#include "Building/GHBlockShellProbe.h"
#include <gametools/destruction/damage.hpp>
#include <gametools/voxel/cell_damage.hpp>
#include <gametools/voxel/footprint.hpp>

namespace GH::Building::Block
{
    namespace V = gametools::voxel;
    static constexpr V::Region FloorGrid{{-10, 0, -10}, {Width, Height, Width}};

    // 只在预测或提交改形时展开当前地基。其他地基、已脱落的片段不参与连通计算。
    static bool ReadGrid(TConstArrayView<uint8> Cells, std::vector<V::MaterialId>& Materials)
    {
        if ((Cells.Num() & 1) || Cells.Num() > 2 * Count) return false;
        Materials.resize(Count);
        int32 Last = INDEX_NONE;
        for (int32 Offset = 0; Offset < Cells.Num(); Offset += 2)
        {
            const int32 I = KeyAt(Cells, Offset);
            const uint8 M = MatAt(Cells, Offset);
            if (I <= Last || I >= Count) return false;
            Materials[I] = M;
            Last = I;
        }
        return true;
    }

    bool Valid(TConstArrayView<uint8> Cells)
    {
        if (Cells.Num() == 2) return KeyAt(Cells, 0) < Count;
        std::vector<V::MaterialId> Materials;
        if (Cells.IsEmpty() || !ReadGrid(Cells, Materials)) return false;
        const auto Parts = V::label_components(FloorGrid, Materials, V::RegionCoverage::Complete);
        return Parts.status == V::ComponentStatus::Success && Parts.sizes.size() == 1;
    }

    static int32 GridIndex(const V::Coord& P)
    {
        return Index({int32(P[0]),int32(P[1]),int32(P[2])});
    }

    static bool ApplyGrid(std::span<V::MaterialId> Materials, const std::vector<V::CellEdit>& Writes,
        TArray<FChange>& Changes, TArray<TArray<uint8>>& Components)
    {
        const auto Delta = V::apply_edits(FloorGrid, Materials, Writes, Side);
        if (Delta.status != V::EditStatus::Success) return false;
        const auto Parts = V::label_components(FloorGrid, Materials, V::RegionCoverage::Complete);
        if (Parts.status != V::ComponentStatus::Success) return false;

        // 以格号而非命令方向排序，反向拖建与正向拖建有相同的扣料、分片结果。
        Changes.Reset(int32(Delta.changes.size()));
        for (const auto& Item : Delta.changes)
        {
            Changes.Add(FChange{GridIndex(Item.cell),
                uint8(Item.before),uint8(Item.after)});
        }
        Changes.Sort([](const FChange& L, const FChange& R) { return L.Index < R.Index; });

        Components.Reset();
        for (const auto N : Parts.sizes) Components.AddDefaulted_GetRef().Reserve(2 * int32(N));
        for (int32 I = 0; I < Count; ++I)
        {
            if (Parts.labels[I]) Append(Components[int32(Parts.labels[I])-1], I, uint8(Materials[I]));
        }
        return true;
    }

    bool PlanEdit(TConstArrayView<uint8> Before, const FStroke& Stroke,
        TArray<FChange>& Changes, TArray<TArray<uint8>>& Components)
    {
        const FIntVector A = Stroke.From, B = Stroke.To;
        if (!Contains(A) || !Contains(B) || Stroke.Tool > ETool::Replace) return false;
        const bool bErase = Stroke.Tool == ETool::Erase;
        const bool bReplace = Stroke.Tool == ETool::Replace;
        if (!bErase && !IsSolidMaterial(Stroke.Material)) return false;
        if ((Stroke.Tool == ETool::Place || bReplace) && A != B) return false;
        if (Stroke.Tool == ETool::Line && (A.X != B.X) + (A.Y != B.Y) + (A.Z != B.Z) > 1) return false;

        const FIntVector Min = A.ComponentMin(B), Max = A.ComponentMax(B);
        const int32 Volume = (Max.X-Min.X+1) * (Max.Y-Min.Y+1) * (Max.Z-Min.Z+1);
        if (Volume > 512) return false;
        std::vector<V::MaterialId> Materials;
        if (!ReadGrid(Before, Materials)) return false;

        const V::MaterialId Target = bErase ? 0 : Stroke.Material;
        std::vector<V::CellEdit> Writes;
        Writes.reserve(Volume);
        for (int32 Z = Min.Z; Z <= Max.Z; ++Z)
        for (int32 Y = Min.Y; Y <= Max.Y; ++Y)
        for (int32 X = Min.X; X <= Max.X; ++X)
        {
            const auto Old = Materials[Index({X,Y,Z})];
            if (Old == Target) continue;
            if (!bErase && bReplace != (Old != 0)) return false;
            Writes.push_back({{X,Y,Z},Target});
        }
        if (Writes.empty()) return false;

        return ApplyGrid(Materials, Writes, Changes, Components);
    }

    bool ShellArea(FIntVector Origin, double RadiusCm, TArray<int32>& Indices)
    {
        if (!Contains(Origin) || !FMath::IsFinite(RadiusCm) || RadiusCm < 0.) return false;
        // V4 只接受整数格半径。向外取整只作粗筛，按厘米复核格心，调参为半格时不会多打一圈。
        const double Radius = FMath::Min(RadiusCm, Size * (2*Width + Height));
        const uint32 Steps = uint32(FMath::CeilToInt(Radius / Size));
        const auto Area = V::collect_cells(FloorGrid, {{Origin.X,Origin.Y,Origin.Z},Steps}, Count);
        if (Area.status != V::FootprintStatus::Success) return false;
        Indices.Reset(int32(Area.cells.size()));
        for (const V::Coord& Cell : Area.cells)
        {
            const FIntVector P{int32(Cell[0]),int32(Cell[1]),int32(Cell[2])};
            const FIntVector D = P - Origin;
            if ((D.X*D.X + D.Y*D.Y + D.Z*D.Z) * Size * Size <= Radius * Radius)
                Indices.Add(Index(P));
        }
        Indices.Sort();
        return true;
    }

    static bool ValidShell(TConstArrayView<uint8> Hits, int32 Power)
    {
        return Power > 0 && !Hits.IsEmpty() && !(Hits.Num() & 1) && Hits.Num() <= 2 * Count;
    }

    bool PlanDenseShell(std::span<uint32> Materials, TConstArrayView<uint8> Hits,
        int32 Power, TMap<int32,int32>& Scars, TArray<FChange>& Changes, TArray<TArray<uint8>>& Components,
        const UWorld* World)
    {
        namespace D = gametools::destruction;
        if (Materials.size() != Count || !ValidShell(Hits,Power)) return false;
        std::vector<V::Coord> Contacts;
        Contacts.reserve(Hits.Num()/2);
        for (int32 I = 0; I < Hits.Num(); I += 2)
        {
            const int32 Key = KeyAt(Hits,I);
            if (Key >= Count || Materials[Key] != MatAt(Hits,I)) return false;
            const FIntVector P = Coord(Key);
            Contacts.push_back({P.X,P.Y,P.Z});
        }

        std::vector<V::CellScar> Existing;
        Existing.reserve(Scars.Num());
        for (const auto& Entry : Scars)
        {
            if (Entry.Key < 0 || Entry.Key >= Count || Entry.Value <= 0) return false;
            const FIntVector P = Coord(Entry.Key);
            Existing.push_back({{P.X,P.Y,P.Z},Materials[Entry.Key],uint32(Entry.Value)});
        }
        const V::MaterialDurability Limits[] = {
            {Wood,uint32(MaxHP(Wood,World))}, {Stone,uint32(MaxHP(Stone,World))},
            {Iron,uint32(MaxHP(Iron,World))}, {Copper,uint32(MaxHP(Copper,World))}
        };
        const V::CellDamageView View{FloorGrid,Materials,Limits,Existing,V::RegionCoverage::Complete};
        const auto Snapshot = V::collect_cell_targets(View,Contacts);
        if (Snapshot.status != V::CellDamageStatus::Success) return false;

        // 同炮的重复格由 V5 去重，D2 按材料逐击减免。临时目标号仅在本次快照内有意义。
        std::vector<D::Durability> Targets;
        std::vector<D::Hit> Shots;
        Targets.reserve(Snapshot.targets.size());
        Shots.reserve(Snapshot.targets.size());
        for (const auto& Target : Snapshot.targets)
        {
            const D::TargetKey Key{D::TargetKind::Cell,Targets.size()};
            Targets.push_back({Key,Target.current,Target.maximum});
            Shots.push_back({Key,uint32(Power),uint32(DamageReduction(uint8(Target.material)))});
        }
        const auto Damage = D::plan_damage(Targets,Shots);
        if (Damage.status != D::DamageStatus::Success) return false;
        std::vector<V::CellResolution> Results;
        Results.reserve(Damage.changes.size());
        for (const auto& Change : Damage.changes)
        {
            const auto& Target = Snapshot.targets[Change.key.id];
            Results.push_back({Target.cell,Target.material,Change.before,Change.after});
        }
        const auto Plan = V::plan_cell_changes(View,Results);
        if (Plan.status != V::CellDamageStatus::Success) return false;
        if (Plan.edits.empty())
        {
            Changes.Reset();
            Components.Reset();
        }
        else if (!ApplyGrid(Materials,Plan.edits,Changes,Components)) return false;
        for (const auto& Cell : Plan.removals) Scars.Remove(GridIndex(Cell));
        for (const auto& Write : Plan.writes) Scars.Add(GridIndex(Write.cell),int32(Write.current));
        return true;
    }

    bool PlanShell(TConstArrayView<uint8> Before, TConstArrayView<uint8> Hits,
        int32 Power, TMap<int32,int32>& Scars, TArray<FChange>& Changes, TArray<TArray<uint8>>& Components,
        const UWorld* World)
    {
        if (!ValidShell(Hits,Power)) return false;
        std::vector<V::MaterialId> Materials;
        if (!ReadGrid(Before,Materials)) return false;
#if WITH_DEV_AUTOMATION_TESTS
        if (ShellTest::Capture) ShellTest::Capture->Decoded = Materials.capacity() * sizeof(V::MaterialId);
#endif
        return PlanDenseShell(Materials,Hits,Power,Scars,Changes,Components,World);
    }
}
