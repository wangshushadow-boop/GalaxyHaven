#pragma once

#include "CoreMinimal.h"
#include "Inventory/GHBagSlots.h"

class SGHPlanetView;
class UGHInventoryComponent;
class SWidget;

namespace GH::Pack
{
    class SFieldPack;
    inline bool Draggable(EEntry Item)
    {
        return Item <= EEntry::Stone || (Item >= EEntry::Foundation && Item <= EEntry::Roof);
    }
    FText Label(EEntry Item);
    TSharedRef<SWidget> MakePack(TWeakObjectPtr<UGHInventoryComponent> Inventory, SGHPlanetView* View = nullptr);
}
