#pragma once

#include "CoreMinimal.h"
#include "Inventory/GHBagSlots.h"

namespace GH::Pack
{
    enum class EPage : uint8 { All, Materials, Tools, Equipment, Chest, Resume };

    // 未同步的空布局和首份完整布局都可能是版本 0。
    inline int32 LayoutVersion(const FGHBagLayout& Layout)
    {
        return Layout.Slots.Num() == Total ? Layout.Version : INDEX_NONE;
    }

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

    inline bool Dragged(FVector2D Start, FVector2D Point) { return (Point - Start).SizeSquared() > 64; }

    // 拖拽只有一个来源。拆堆松手后仍在搬运，但不再占用地表的鼠标捕获。
    struct FBagDrag
    {
        int32 Source = INDEX_NONE;
        int32 Hover = INDEX_NONE;
        EEntry Item = EEntry::Empty;
        int32 Amount = 0;
        FVector2D Pointer = FVector2D::ZeroVector;

        bool Active() const { return Source != INDEX_NONE; }
        bool Pressed() const { return Active() && !bCarrying; }
        bool Carrying() const { return bCarrying; }
        bool Partial() const { return bPartial; }
        bool Pulling() const { return bPulling; }
        bool Moved() const { return Dragged(Start,Pointer); }

        void Begin(int32 Index, const FGHBagSlot& Slot, FVector2D Point, bool bHalf, bool bSingle);
        void Carry(int32 Index, EEntry Entry, int32 Count, FVector2D Point);
        void Move(FVector2D Point, int32 Target, bool bOutside, bool bOverBar);
        bool SetAmount(int64 Requested, const FGHBagLayout& Layout);
        bool CanBind(EEntry Entry, const FGHBagLayout& Layout) const;
    private:
        FVector2D Start = FVector2D::ZeroVector;
        bool bPartial = false;
        bool bCarrying = false;
        bool bPulling = false;
    };

    // 星图和地表共用本局浏览记录。窗口锚点不同，地表重建时单独恢复其偏移。
    struct FPackMemory
    {
        EPage Tab = EPage::All;
        int32 Index = INDEX_NONE;
        EEntry Item = EEntry::Empty;
        uint64 Instance = 0;
        void Select(EPage Page, const FGHBagLayout& Layout, int32 Slot, EEntry Template);
        int32 Restore(const FGHBagLayout& Layout);
        // 全部页直接使用服务端的格位。各分类仅在本局共用显示位置。
        FCategoryLayout Pages[int32(EPage::Chest)];
        TSharedPtr<FVector2D> FieldOffset = MakeShared<FVector2D>(FVector2D::ZeroVector);
    };

    // 分类格与真实背包槽位不同。只有确认需要修改库存时，To 才作为服务端目标。
    struct FSlotMove
    {
        int32 From, To, Count, Version, Blank;
        FText Message{};
        enum class EResult { Rejected, Reordered, Submit };
        EResult Prepare(const FGHBagLayout& Layout, EPage Tab, FPackMemory& Memory);
    };
    class SFieldPack;
    inline bool Draggable(EEntry Item) { return Item == EEntry::Soil; }
    FText Label(EEntry Item);
}
