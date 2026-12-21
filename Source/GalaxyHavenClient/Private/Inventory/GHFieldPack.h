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

    // 分类页只记录位置。Index 用于访问当前库存快照，换格后按物品和实例号重新定位。
    struct FPageSlot
    {
        EEntry Item = EEntry::Empty;
        uint64 Instance = 0;
        int32 Index = INDEX_NONE;
    };

    struct FCategoryLayout
    {
        TArray<FPageSlot> Positions;
        int32 Version = INDEX_NONE;
        void Refresh(EPage Page, const FGHBagLayout& Bag);
        bool Relocate(int32 From, int32 To, int32 Blank);
        void Sort();
    };

    EPage Category(EEntry Item);

    // 星图和地表共用本局浏览记录。窗口锚点不同，地表重建时单独恢复其偏移。
    struct FPackMemory
    {
        EPage Tab = EPage::All;
        int32 Index = INDEX_NONE;
        EEntry Item = EEntry::Empty;
        uint64 Instance = 0;
        // 全部页直接使用服务端的格位。各分类仅在本局共用显示位置。
        FCategoryLayout Pages[int32(EPage::Chest)];
        TSharedPtr<FVector2D> FieldOffset = MakeShared<FVector2D>(FVector2D::ZeroVector);
    };
    class SFieldPack;
    TOptional<Building::EPart> PartFor(EEntry Item);
    EEntry EntryFor(Building::EPart Part);
    bool CatalogTemplate(EEntry Item);
    uint8 MaterialForEntry(EEntry Item);
    EEntry EntryForBlock(uint8 Material);
    EEntry EntryForModule(uint8 Material);
    bool Draggable(EEntry Item);
    FText Label(EEntry Item);
    TSharedRef<SWidget> MakePack(TWeakObjectPtr<UGHInventoryComponent> Inventory, SGHPlanetView* View = nullptr);
}
