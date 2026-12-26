#pragma once

#include "Inventory/GHMaterials.h"

enum class EGHShape : uint8;

namespace GH::Stock
{
    inline constexpr int32 MaterialCount = 9;
    inline constexpr int32 LengthCount = 4;
    inline constexpr int32 SlotCount = MaterialCount * LengthCount;
    inline constexpr int32 Capacity = 1000000;
    inline constexpr int32 UnitsPerItem = 1000000; // 原料不足一份时存百万分之一份。
    using FCounts = std::array<int32, SlotCount>;
    using FReturns = std::array<int64, Inventory::ResourceCount>;

    inline bool ValidMaterial(uint8 Material) { return Material >= 1 && Material <= MaterialCount; }
    GALAXYHAVENGAMEPLAY_API int32 Index(uint8 Material, EGHShape Shape);
    GALAXYHAVENGAMEPLAY_API bool GetIngredients(uint8 Material, EGHShape Shape, Inventory::FAmounts& Out);
    GALAXYHAVENGAMEPLAY_API EGHShape Choose(TConstArrayView<int32> Counts, uint8 Material,
        double RequiredCm, EGHShape Lock = EGHShape{});

    // 每段记录沿两点连线量出的起止位置，平接处不额外消耗长度。
    struct FSegment
    {
        EGHShape Shape;
        double StartCm;
        double EndCm;
    };

    GALAXYHAVENGAMEPLAY_API bool PlanSpan(TConstArrayView<int32> Counts, uint8 Material, double LengthCm,
        TArray<FSegment>& Result, EGHShape Lock = EGHShape{});
}
