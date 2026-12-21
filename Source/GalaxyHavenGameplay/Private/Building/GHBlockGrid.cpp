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
    // 令向上方向为最外轴，网格与网络格号一致，分段之间仍参与同一次六面连通计算。
    static V::Region Grid(const FSectionLayout& Layout)
    {
        return {{-Width/2, -Width/2, 0}, {Width, Width, Layout.Num() / Slice}};
    }

    // 只在预测或提交改形时展开当前地基。其他地基、已脱落的片段不参与连通计算。
    static bool ReadGrid(TConstArrayView<uint8> Cells, FSectionLayout& Layout, std::vector<V::MaterialId>& Materials)
    {
        if (!Layout.Include(Cells) || !Layout.Prepare()) return false;
        Materials.resize(Layout.Num());
        for (int32 Offset = 0; Offset < Cells.Num(); Offset += Stride)
            Materials[Layout.Offset(KeyAt(Cells,Offset))] = MatAt(Cells,Offset);
        return true;
    }

    bool Valid(TConstArrayView<uint8> Cells)
    {
        if (Cells.Num() == Stride) return ValidIndex(KeyAt(Cells, 0)) && IsSolidMaterial(MatAt(Cells,0));
        FSectionLayout Layout;
        std::vector<V::MaterialId> Materials;
        if (Cells.IsEmpty() || !ReadGrid(Cells, Layout, Materials)) return false;
        const auto Parts = V::label_components(Grid(Layout), Materials, V::RegionCoverage::Complete);
        return Parts.status == V::ComponentStatus::Success && Parts.sizes.size() == 1;
    }

    static int64 GridIndex(const FSectionLayout& Layout, const V::Coord& P)
    {
        return Index({int32(P[0]),Layout.Rows[int32(P[2])],int32(P[1])});
    }

    static bool ApplyGrid(const FSectionLayout& Layout, std::span<V::MaterialId> Materials, const std::vector<V::CellEdit>& Writes,
        TArray<FChange>& Changes, TArray<TArray<uint8>>& Components)
    {
        const auto Delta = V::apply_edits(Grid(Layout), Materials, Writes, Side);
        if (Delta.status != V::EditStatus::Success) return false;
        const auto Parts = V::label_components(Grid(Layout), Materials, V::RegionCoverage::Complete);
        if (Parts.status != V::ComponentStatus::Success) return false;

        size_t Count = 0;
        for (const auto SizeOfPart : Parts.sizes) Count += SizeOfPart;
        if (Count > MaxCells) return false;
        // 以格号而非命令方向排序，反向拖建与正向拖建有相同的扣料、分片结果。
        Changes.Reset(int32(Delta.changes.size()));
        for (const auto& Item : Delta.changes)
        {
            Changes.Add(FChange{GridIndex(Layout,Item.cell),
                uint8(Item.before),uint8(Item.after)});
        }
        Changes.Sort([](const FChange& L, const FChange& R) { return L.Index < R.Index; });

        Components.Reset();
        for (const auto N : Parts.sizes) Components.AddDefaulted_GetRef().Reserve(Stride * int32(N));
        for (int32 I = 0; I < int32(Materials.size()); ++I)
        {
            if (Parts.labels[I]) Append(Components[int32(Parts.labels[I])-1], Layout.KeyAtOffset(I), uint8(Materials[I]));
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
        const int64 Volume = int64(Max.X-Min.X+1) * (Max.Y-Min.Y+1) * (Max.Z-Min.Z+1);
        if (Volume > MaxStroke) return false;
        FSectionLayout Layout;
        std::vector<V::MaterialId> Materials;
        for (int32 S = Section(Min.Y); S <= Section(Max.Y); ++S) Layout.Starts.FindOrAdd(S);
        if (!ReadGrid(Before, Layout, Materials)) return false;

        const V::MaterialId Target = bErase ? 0 : Stroke.Material;
        std::vector<V::CellEdit> Writes;
        Writes.reserve(Volume);
        for (int32 Z = Min.Z; Z <= Max.Z; ++Z)
        for (int32 Y = Min.Y; Y <= Max.Y; ++Y)
        for (int32 X = Min.X; X <= Max.X; ++X)
        {
            const int32 Slot = Layout.Offset(Index({X,Y,Z}));
            const auto Old = Materials[Slot];
            if (Old == Target) continue;
            if (!bErase && bReplace != (Old != 0)) return false;
            Writes.push_back({{X,Z,Slot / Slice},Target});
        }
        if (Writes.empty()) return false;

        return ApplyGrid(Layout,Materials, Writes, Changes, Components);
    }

    bool ShellArea(FIntVector Origin, double RadiusCm, TArray<int64>& Indices)
    {
        if (!Contains(Origin) || !FMath::IsFinite(RadiusCm) || RadiusCm < 0.) return false;
        // V4 用完整的物理坐标裁剪射程，不能把紧凑临时区的空行当成真实距离。
        if (RadiusCm > 200.) return false;
        const uint32 Steps = uint32(FMath::CeilToInt(RadiusCm / Size));
        const V::Region Window{{-Width/2,-Width/2,int64(Origin.Y)-Steps},{Width,Width,2*Steps+1}};
        const auto Area = V::collect_cells(Window, {{Origin.X,Origin.Z,Origin.Y},Steps}, MaxCells);
        if (Area.status != V::FootprintStatus::Success) return false;
        Indices.Reset(int32(Area.cells.size()));
        for (const V::Coord& Cell : Area.cells)
        {
            const FIntVector P{int32(Cell[0]),int32(Cell[2]),int32(Cell[1])};
            const FIntVector D = P - Origin;
            if (Contains(P) && (D.X*D.X + D.Y*D.Y + D.Z*D.Z) * Size * Size <= RadiusCm * RadiusCm)
                Indices.Add(Index(P));
        }
        Indices.Sort();
        return true;
    }

    static bool ValidShell(TConstArrayView<uint8> Hits, int32 Power)
    {
        return Power > 0 && !Hits.IsEmpty() && !(Hits.Num() % Stride) && Hits.Num() <= Stride * MaxCells;
    }

    bool PlanSectionShell(const FSectionLayout& Layout, std::span<uint32> Materials, TConstArrayView<uint8> Hits,
        int32 Power, TMap<int64,int32>& Scars, TArray<FChange>& Changes, TArray<TArray<uint8>>& Components,
        const UWorld* World)
    {
        namespace D = gametools::destruction;
        if (Materials.empty() || Materials.size() != size_t(Layout.Num()) || !ValidShell(Hits,Power)) return false;
        std::vector<V::Coord> Contacts;
        Contacts.reserve(Hits.Num()/Stride);
        for (int32 I = 0; I < Hits.Num(); I += Stride)
        {
            const int64 Key = KeyAt(Hits,I);
            const int32 Slot = Layout.Offset(Key);
            if (Slot == INDEX_NONE || !IsSolidMaterial(MatAt(Hits,I)) || Materials[Slot] != MatAt(Hits,I)) return false;
            const FIntVector P = Coord(Key);
            Contacts.push_back({P.X,P.Z,Slot / Slice});
        }

        std::vector<V::CellScar> Existing;
        Existing.reserve(Scars.Num());
        for (const auto& Entry : Scars)
        {
            const int32 Slot = Layout.Offset(Entry.Key);
            if (Slot == INDEX_NONE || Entry.Value <= 0) return false;
            const FIntVector P = Coord(Entry.Key);
            Existing.push_back({{P.X,P.Z,Slot / Slice},Materials[Slot],uint32(Entry.Value)});
        }
        const V::MaterialDurability Limits[] = {
            {Wood,uint32(MaxHP(Wood,World))}, {Stone,uint32(MaxHP(Stone,World))},
            {Iron,uint32(MaxHP(Iron,World))}, {Copper,uint32(MaxHP(Copper,World))}
        };
        const V::CellDamageView View{Grid(Layout),Materials,Limits,Existing,V::RegionCoverage::Complete};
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
        else if (!ApplyGrid(Layout,Materials,Plan.edits,Changes,Components)) return false;
        for (const auto& Cell : Plan.removals) Scars.Remove(GridIndex(Layout,Cell));
        for (const auto& Write : Plan.writes) Scars.Add(GridIndex(Layout,Write.cell),int32(Write.current));
        return true;
    }

    bool PlanShell(TConstArrayView<uint8> Before, TConstArrayView<uint8> Hits,
        int32 Power, TMap<int64,int32>& Scars, TArray<FChange>& Changes, TArray<TArray<uint8>>& Components,
        const UWorld* World)
    {
        if (!ValidShell(Hits,Power)) return false;
        FSectionLayout Layout;
        std::vector<V::MaterialId> Materials;
        if (!ReadGrid(Before,Layout,Materials)) return false;
#if WITH_DEV_AUTOMATION_TESTS
        if (ShellTest::Capture) ShellTest::Capture->Decoded = Materials.capacity() * sizeof(V::MaterialId);
#endif
        return PlanSectionShell(Layout,Materials,Hits,Power,Scars,Changes,Components,World);
    }
}
