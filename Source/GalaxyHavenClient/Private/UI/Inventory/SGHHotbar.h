#pragma once

#include "UI/Inventory/GHHotbar.h"
#include "Widgets/SCompoundWidget.h"

class SBox;
class SBorder;

namespace GH::Pack
{
    class SFieldPack;

    // 拖动由地表捕获，单击走与数字键相同的入口。
    class SHotbar : public SCompoundWidget
    {
    public:
        DECLARE_DELEGATE_RetVal_OneParam(FReply, FUseSlot, int32);
        SLATE_BEGIN_ARGS(SHotbar) {}
            SLATE_EVENT(FUseSlot, OnUse)
        SLATE_END_ARGS()

        void Construct(const FArguments&, TSharedRef<FHotbar> InModel, TSharedRef<SFieldPack> Backpack);
        TSharedRef<SWidget> ToggleButton();
        bool Contains(FVector2D Point) const;
        void Refresh(EEntry Active, FGHPartSpec Spec = {});
        FHotbar& Model() const { return *Bindings; }
        EBindingState State(const FBinding& Choice) const;
        bool PointAt(FVector2D Point, const FBinding& Choice);
        void ReloadDesigns();
        bool BindChoice(const FBinding& Choice);

    private:
        const FSlateBrush* Background(int32 Index) const;
        TSharedPtr<FHotbar> Bindings;
        TSharedPtr<SFieldPack> Pack;
        TWeakPtr<SWidget> Toggle;
        TSharedPtr<SBorder> Cells[FHotbar::Count];
        TSharedPtr<SBox> Icons[FHotbar::Count];
        bool bEnglish = false;
        int32 Version = INDEX_NONE;
        uint32 CachedRevision = 0;
    };
}
