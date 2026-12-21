#pragma once

#include "Building/GHBlockGrid.h"
#include <span>

namespace GH::Building::Block
{
    // 仅在一次编辑或分片内将实有段映射到 GameTools 的紧凑区域。
    // 两个不相邻段之间只放一行空格，既不穿越空区连通，也不展开空区。
    struct FSectionLayout
    {
        TMap<int32,int32> Starts;
        TArray<int32> Rows;

        bool Include(TConstArrayView<uint8> Cells)
        {
            if (!ValidEncoding(Cells)) return false;
            int32 Previous = MIN_int32;
            for (int32 I = 0; I < Cells.Num(); I += Stride)
            {
                const int32 Number = SectionOf(KeyAt(Cells,I));
                if (Number != Previous) Starts.FindOrAdd(Number);
                Previous = Number;
            }
            return true;
        }

        bool Prepare()
        {
            // 为临时材料、标签和归属区设内存预算，与楼层编号及空区高度无关。
            constexpr int32 ScratchCells = 8 * 1024 * 1024;
            if (Starts.Num() > ScratchCells / SectionCells) return false;
            Starts.KeySort([](int32 A, int32 B) { return A < B; });
            int32 Previous = MIN_int32;
            Rows.Reset();
            for (auto& Entry : Starts)
            {
                if (!Rows.IsEmpty() && Entry.Key != Previous + 1) Rows.Add(MIN_int32);
                Entry.Value = Num();
                for (int32 Y = 0; Y < Side; ++Y) Rows.Add(Entry.Key * Side + Y);
                Previous = Entry.Key;
            }
            return Num() <= ScratchCells;
        }

        int32 Num() const { return Rows.Num() * Slice; }

        int32 Offset(int64 Key) const
        {
            if (!ValidIndex(Key)) return INDEX_NONE;
            const auto* Start = Starts.Find(SectionOf(Key));
            return Start ? *Start + LocalIndex(Key) : INDEX_NONE;
        }

        int64 KeyAtOffset(int32 I) const
        {
            const int32 Y = Rows[I / Slice];
            checkSlow(Y != MIN_int32);
            return Index({-Width/2,Y,-Width/2}) + I % Slice;
        }
    };

    bool PlanSectionShell(const FSectionLayout& Layout, std::span<uint32> Materials, TConstArrayView<uint8> Hits,
        int32 Power, TMap<int64,int32>& Scars, TArray<FChange>& Changes, TArray<TArray<uint8>>& Components,
        const UWorld* World = nullptr);
}
