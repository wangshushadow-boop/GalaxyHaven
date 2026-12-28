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

    struct FCraftQuote
    {
        Inventory::EChange Status = Inventory::EChange::Invalid;
        int32 Maximum = 0;
        Inventory::FAmounts Cost{};
    };

    struct GALAXYHAVENGAMEPLAY_API FDelta
    {
        FCounts Changes{};
        FReturns Returns{};
        bool HasCharge() const { return Changes != FCounts{} || Returns != FReturns{}; }
    };

    inline bool ValidMaterial(uint8 Material) { return Material >= 1 && Material <= MaterialCount; }
    inline int32 MaterialRow(uint8 Material) { return ValidMaterial(Material) ? Material-1 : INDEX_NONE; }
    GALAXYHAVENGAMEPLAY_API int32 Index(uint8 Material, EGHShape Shape);
    GALAXYHAVENGAMEPLAY_API bool GetIngredients(uint8 Material, EGHShape Shape, Inventory::FAmounts& Out);
}
