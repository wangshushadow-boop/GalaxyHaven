#pragma once

#include "Inventory/GHHotbar.h"
#include "Widgets/SCompoundWidget.h"

class UGHPlayerSettings;
class SBox;
class SBorder;

namespace GH::Pack
{
    // 拖动由地表捕获，单击走与数字键相同的入口。
    class SHotbar : public SCompoundWidget
    {
    public:
        DECLARE_DELEGATE_RetVal_OneParam(FReply, FUseSlot, int32);
        SLATE_BEGIN_ARGS(SHotbar) {}
            SLATE_ARGUMENT(UGHPlayerSettings*, Preferences)
            SLATE_EVENT(FUseSlot, OnUse)
        SLATE_END_ARGS()

        void Construct(const FArguments&, TSharedRef<FHotbar> Model, TSharedRef<SFieldPack> Backpack);
        void Refresh(EEntry Active);
        bool PointAt(FVector2D Point, EEntry Item);
        void Drop(EEntry Item);
        void ClearTarget();
        TSharedRef<SWidget> DragLayer();
        void ShowDrag(FVector2D Point, EEntry Item);
        EEntry At(int32 Index) const { return Bindings->At(Index); }
        bool IsTarget() const { return bOverBar; }
        bool CanDropHere() const { return bAllowed; }

    private:
        const FSlateBrush* Background(int32 Index) const;
        TSharedPtr<FHotbar> Bindings;
        TSharedPtr<SFieldPack> Pack;
        TSharedPtr<SBorder> Cells[FHotbar::Count];
        TSharedPtr<SBox> Icons[FHotbar::Count];
        TSharedPtr<SBox> DragIcon;
        TSharedPtr<SWidget> LayerRoot;
        EEntry DragItem = EEntry::Empty;
        EEntry Current = EEntry::Empty;
        int32 Version = INDEX_NONE;
        int32 Target = INDEX_NONE;
        bool bOverBar = false;
        bool bAllowed = false;
    };
}
