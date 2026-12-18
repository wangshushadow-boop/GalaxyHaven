#include "Building/GHBlockGrid.h"
#include <gametools/voxel/components.hpp>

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
            if (I <= Last || I >= Count || (M != Wood && M != Stone)) return false;
            Materials[I] = M;
            Last = I;
        }
        return true;
    }

    bool Valid(TConstArrayView<uint8> Cells)
    {
        if (Cells.Num() == 2) return KeyAt(Cells, 0) < Count &&
            (MatAt(Cells, 0) == Wood || MatAt(Cells, 0) == Stone);
        std::vector<V::MaterialId> Materials;
        if (Cells.IsEmpty() || !ReadGrid(Cells, Materials)) return false;
        const auto Parts = V::label_components(FloorGrid, Materials, V::RegionCoverage::Complete);
        return Parts.status == V::ComponentStatus::Success && Parts.sizes.size() == 1;
    }

    bool PlanEdit(TConstArrayView<uint8> Before, const FStroke& Stroke,
        TArray<FChange>& Changes, TArray<TArray<uint8>>& Components)
    {
        const FIntVector A = Stroke.From, B = Stroke.To;
        if (!Contains(A) || !Contains(B) || Stroke.Tool > ETool::Replace) return false;
        const bool bErase = Stroke.Tool == ETool::Erase;
        const bool bReplace = Stroke.Tool == ETool::Replace;
        if (!bErase && Stroke.Material != Wood && Stroke.Material != Stone) return false;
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

        const auto Delta = V::apply_edits(FloorGrid, Materials, Writes, Side);
        if (Delta.status != V::EditStatus::Success) return false;
        const auto Parts = V::label_components(FloorGrid, Materials, V::RegionCoverage::Complete);
        if (Parts.status != V::ComponentStatus::Success) return false;

        // 以格号而非命令方向排序，反向拖建与正向拖建有相同的扣料、分片结果。
        Changes.Reset(int32(Delta.changes.size()));
        for (const auto& Item : Delta.changes)
        {
            const auto& P = Item.cell;
            Changes.Add(FChange{Index({int32(P[0]),int32(P[1]),int32(P[2])}),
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
}
