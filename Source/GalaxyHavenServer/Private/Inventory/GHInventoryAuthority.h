#pragma once

#include "Inventory/GHInventoryComponent.h"

class FGHInventoryAuthority
{
public:
    static void Drop(UGHInventoryComponent& Bag, const FGHActorIntent& Intent, int32 Index, int32 Count, int32 LayoutVersion, bool bDiscard);
    static void DropStock(UGHInventoryComponent& Bag, const FGHActorIntent& Intent, uint8 Material, EGHShape Shape, int32 Count, int32 ExpectedRevision);
    static void BuildChest(UGHInventoryComponent& Bag, const FGHActorIntent& Intent, int32 ExpectedRevision, int32 ExpectedWoodCost);
    static void Move(UGHInventoryComponent& Bag, const FGHActorIntent& Intent, int32 From, int32 To, int32 Amount, int32 LayoutVersion);
    static void Sort(UGHInventoryComponent& Bag, int32 LayoutVersion);
    static void Transfer(UGHInventoryComponent& Bag, const FGHActorIntent& Intent, uint8 Item, bool bToChest, int32 Amount, int32 ExpectedRevision);
};
