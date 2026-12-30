#pragma once

#include "Debug/GHParamId.h"
#include "Inventory/GHMaterials.h"
#include "Shared/GHAction.h"

class AActor;
class UGHInventoryComponent;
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

    struct FHarvestPlan
    {
        int32 Remaining = 0;
        Inventory::FAmounts Gains{};
    };

    GALAXYHAVENGAMEPLAY_API EGHResult PlanHarvest(const FCampSource& Source, int32 Remaining, FGHInventorySnapshot& Bag,
        FHarvestPlan& Out, const UWorld* World, const FGHInventoryReservation& Pending);

    // 地形的最终扣料回调复用此入口；世界提交完成后才发布通知。
    GALAXYHAVENGAMEPLAY_API bool DepositHarvest(UGHInventoryComponent& Bag, int32 Previous,
        const Inventory::FAmounts& Gains, FText& Error);

    // 一次入包只有一份通知，多种矿物一起送达。操作号沿用该玩家跨重连保留的库存版本。
    class GALAXYHAVENGAMEPLAY_API FHarvestReceipt
    {
    public:
        AActor& Player;
        int32 Operation;
        Inventory::FAmounts Gains;

        DECLARE_DELEGATE_RetVal_OneParam(bool, FCheck, const FHarvestReceipt&);
        static FCheck Admission;
        static bool CanCommit(AActor& Player, int32 Previous, const Inventory::FAmounts& Gains);
        DECLARE_EVENT_OneParam(FHarvestReceipt, FConfirmed, const FHarvestReceipt&);
        static FConfirmed Confirmed;
        static void Publish(AActor& Player, int32 Previous, const Inventory::FAmounts& Gains);
    };
}
