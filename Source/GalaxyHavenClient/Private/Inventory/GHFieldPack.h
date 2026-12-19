#pragma once

#include "CoreMinimal.h"
#include "Inventory/GHBagSlots.h"

namespace GH::Building { enum class EPart : uint8; }

class SGHPlanetView;
class UGHInventoryComponent;
class SWidget;

namespace GH::Pack
{
    enum class EPage : uint8 { All, Materials, Tools, Equipment, Building, Chest };
    class SFieldPack;
    TOptional<Building::EPart> PartFor(EEntry Item);
    EEntry EntryFor(Building::EPart Part);
    bool CatalogTemplate(EEntry Item);
    bool Draggable(EEntry Item);
    FText Label(EEntry Item);
    TSharedRef<SWidget> MakePack(TWeakObjectPtr<UGHInventoryComponent> Inventory, SGHPlanetView* View = nullptr);
}
