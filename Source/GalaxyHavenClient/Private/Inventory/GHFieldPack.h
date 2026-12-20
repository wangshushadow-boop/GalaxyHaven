#pragma once

#include "CoreMinimal.h"
#include "Inventory/GHBagSlots.h"

namespace GH::Building { enum class EPart : uint8; }

class SGHPlanetView;
class UGHInventoryComponent;
class SWidget;

namespace GH::Pack
{
    enum class EPage : uint8 { All, Materials, Tools, Equipment, Building, Chest, Resume };

    // 星图和地表共用本局浏览记录。窗口锚点不同，地表重建时单独恢复其偏移。
    struct FPackMemory
    {
        EPage Tab = EPage::All;
        int32 Index = INDEX_NONE;
        EEntry Item = EEntry::Empty;
        uint64 Instance = 0;
        TSharedPtr<FVector2D> FieldOffset = MakeShared<FVector2D>(FVector2D::ZeroVector);
    };
    class SFieldPack;
    TOptional<Building::EPart> PartFor(EEntry Item);
    EEntry EntryFor(Building::EPart Part);
    bool CatalogTemplate(EEntry Item);
    bool Draggable(EEntry Item);
    FText Label(EEntry Item);
    TSharedRef<SWidget> MakePack(TWeakObjectPtr<UGHInventoryComponent> Inventory, SGHPlanetView* View = nullptr);
}
