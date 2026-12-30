#pragma once

#include "Debug/GHParamId.h"
#include "Inventory/GHMaterials.h"
#include "Shared/GHAction.h"

struct FGHInventorySnapshot;
struct FGHInventoryReservation;

namespace GH::Resource
{
    // 表序对应营地复制的点位顺序，库存和刷新计时只由设施持有。
    struct FCampSource
    {
        EGHAction Action;
        Inventory::EResource Item;
        EGHParam YieldParam;
        GALAXYHAVENGAMEPLAY_API int32 Quantity(const UWorld* World) const;
    };
    inline constexpr FCampSource CampSources[] = {
        {EGHAction::Harvest, Inventory::Wood, EGHParam::WoodYield},
        {EGHAction::Mine, Inventory::Metal, EGHParam::MetalYield}
    };

    constexpr int32 CampSlot(EGHAction Action)
    {
        for (int32 I = 0; I < int32(UE_ARRAY_COUNT(CampSources)); ++I)
            if (CampSources[I].Action == Action) return I;
        return INDEX_NONE;
    }

    inline bool CanGather(uint8 Material)
    {
        if (Material >= Inventory::MaterialCount()) return false;
        for (const auto& Source : CampSources) if (Source.Item == Material) return true;
        return Material >= Inventory::Soil && Material <= Inventory::CopperOre;
    }

    // 只更改调用方的点位和背包候选，正式扣减在库存提交时执行。
    GALAXYHAVENGAMEPLAY_API EGHResult PlanHarvest(const FCampSource& Source, int32& Remaining, FGHInventorySnapshot& Bag,
        const UWorld* World, const FGHInventoryReservation& Pending);
}
