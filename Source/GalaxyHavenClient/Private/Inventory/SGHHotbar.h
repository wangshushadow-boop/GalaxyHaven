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
        void Refresh(EEntry Active, FGHPartSpec Spec = {});
        FBinding Get(int32 Index) const { return Bindings->Get(Index); }
        FBinding Selection(EEntry Item) const { return Bindings->Selection(Item); }
        bool Choose(EEntry Item, FGHPartSpec Spec) { return Bindings->Choose(Item, Spec); }
        bool PointAt(FVector2D Point, EEntry Item, bool bDesign = false);
        void ReloadDesigns();
        FText DesignName(FGuid Id) const { return FText::FromString(DesignNames.FindRef(Id)); }
        bool BindDesign(const FBinding& Choice);
        FText Describe(int32 Index) const;
        const TArray<FBinding>& Designs() const { return DesignKeys; }
        void SetActiveDesign(FBinding Choice) { ActiveDesign = Choice; }

        void Drop(EEntry Item);
        bool BindSlot(int32 Index, EEntry Item);
        void ClearTarget();
        EEntry At(int32 Index) const { return Bindings->At(Index); }
        bool IsTarget() const { return bOverBar; }
        bool CanDropHere() const { return bAllowed; }

    private:
        const FSlateBrush* Background(int32 Index) const;
        TSharedPtr<FHotbar> Bindings;
        TSharedPtr<SFieldPack> Pack;
        TSharedPtr<SBorder> Cells[FHotbar::Count];
        TSharedPtr<SBox> Icons[FHotbar::Count];
        TMap<FGuid,FString> DesignNames;
        TArray<FBinding> DesignKeys;
        FBinding Current, ActiveDesign;
        bool bEnglish = false;
        int32 Version = INDEX_NONE;
        int32 Target = INDEX_NONE;
        bool bOverBar = false;
        bool bAllowed = false;
    };
}
