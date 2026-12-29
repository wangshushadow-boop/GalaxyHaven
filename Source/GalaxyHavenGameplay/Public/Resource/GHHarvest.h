#pragma once

#include "Inventory/GHMaterials.h"

class AActor;
class UGHInventoryComponent;
struct FGHInventorySnapshot;
struct FGHInventoryReservation;

namespace GH::Resource
{
    // 营地采木、采矿和地表采挖能直接产出的材料。合成品和交易品不产生采集记录。
    inline bool CanGather(uint8 Material)
    {
        using namespace Inventory;
        return Material < MaterialCount() && (Material == Wood || Material == Metal ||
            (Material >= Soil && Material <= CopperOre));
    }

    struct FHarvestPlan
    {
        int32 Remaining = 0;
        Inventory::FAmounts Gains{};
    };

    GALAXYHAVENGAMEPLAY_API EGHResult PlanHarvest(bool bWood, int32 Remaining, FGHInventorySnapshot& Bag,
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
