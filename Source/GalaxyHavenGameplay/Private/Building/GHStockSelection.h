#pragma once

#include "Building/GHConstruction.h"
#include <gametools/building/stock.hpp>

namespace GH::Stock
{
    // 拖建时各组复用暂存区。只有整组报价通过才写回毛坯与余量。
    struct FGroupQuote
    {
        bool Plan(TConstArrayView<int32> Counts, TConstArrayView<Building::FPiece> Members,
            Building::FConstructionCost& Cost);
        void Apply(TArrayView<Building::FPiece> Members) const;

        FCounts Remaining;
    private:
        struct FReplacement
        {
            int32 Index;
            EGHShape Shape;
            double StartCm;
            double EndCm;
        };
        TArray<FReplacement,TInlineAllocator<8>> Replacements;
        TArray<gametools::building::StockNeed,TInlineAllocator<8>> Needs;
        TArray<int32,TInlineAllocator<8>> Choices;
    };
}
