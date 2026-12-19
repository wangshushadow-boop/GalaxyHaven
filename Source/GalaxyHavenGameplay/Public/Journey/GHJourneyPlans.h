#pragma once
#include "Journey/GHJourney.h"
#include "Inventory/GHInventoryComponent.h"

// 客户端可用同一报价和配方预览，服务端始终从自己的快照重新计算。
namespace GH::Journey
{
    inline constexpr int32 RulesVersion = 1;
    struct FPrice
    {
        Inventory::EResource Item;
        int32 Quantity;
        int64 Coins;
    };
    GALAXYHAVENGAMEPLAY_API TOptional<FPrice> Price(EGHAction Action);
    GALAXYHAVENGAMEPLAY_API EGHResult Exchange(EGHAction Action, FGHInventorySnapshot& Bag, int64& Balance);
    GALAXYHAVENGAMEPLAY_API EGHResult Recipe(bool bEquipment, FGHInventorySnapshot& Bag, int32& Products);
    GALAXYHAVENGAMEPLAY_API EGHResult Harvest(bool bWood, int32 Remaining, FGHInventorySnapshot& Bag, int32& After);
    GALAXYHAVENGAMEPLAY_API EGHResult Advance(EGHAction Action, FGHJournal& State);
    GALAXYHAVENGAMEPLAY_API EGHResult Learn(FGHJournal& State);
    GALAXYHAVENGAMEPLAY_API int32 Drop(uint32 Ticket);
    GALAXYHAVENGAMEPLAY_API uint32 TotalWeight();
}
