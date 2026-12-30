#pragma once

#include "Inventory/GHMaterials.h"
#include "Shared/GHResult.h"

struct FGHInventorySnapshot;
struct FGHOffer;

// 只修改调用者的候选值。报价的正数表示玩家获得，负数表示付出。
namespace GH::Economy
{
    struct FPrice
    {
        Inventory::EResource Item;
        int32 Quantity;
        int64 Coins;
    };

    GALAXYHAVENGAMEPLAY_API TOptional<int64> TradeValue(int32 UnitPrice, int32 Quantity);
    GALAXYHAVENGAMEPLAY_API TOptional<FPrice> Price(const FGHOffer* Line, const UWorld* World);
    GALAXYHAVENGAMEPLAY_API EGHResult ApplyBalance(int64& Balance, int64 Delta);
    GALAXYHAVENGAMEPLAY_API EGHResult Exchange(const FGHOffer* Line, FGHInventorySnapshot& Bag,
        int64& Balance, const UWorld* World);
}
