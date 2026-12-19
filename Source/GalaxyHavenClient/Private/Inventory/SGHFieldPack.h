#pragma once

#include "Inventory/GHFieldPack.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Input/SButton.h"
#include "Engine/Texture2D.h"

class SBorder;
class SUniformGridPanel;
class SGHMovableWindow;
class UTexture2D;

namespace GH::Pack
{
    class SFieldPack : public SCompoundWidget
    {
    public:
        SLATE_BEGIN_ARGS(SFieldPack) {}
            SLATE_EVENT(FOnClicked, OnClose)
        SLATE_END_ARGS()
        void Construct(const FArguments&, TWeakObjectPtr<UGHInventoryComponent> Inventory, SGHPlanetView* Surface);
        virtual void Tick(const FGeometry&, double, float) override;
        virtual FReply OnMouseButtonUp(const FGeometry&, const FPointerEvent&) override;
        virtual FReply OnMouseMove(const FGeometry&, const FPointerEvent&) override;
        virtual void OnMouseCaptureLost(const FCaptureLostEvent&) override { if (!bCarrying) ResetDrag(); }
        virtual FReply OnKeyDown(const FGeometry&,const FKeyEvent&) override;
        virtual bool SupportsKeyboardFocus() const override { return true; }
        virtual int32 OnPaint(const FPaintArgs&,const FGeometry&,const FSlateRect&,FSlateWindowElementList&,
            int32,const FWidgetStyle&,bool) const override;

        void Open(EPage Page = EPage::All);
        bool MovePointer(FVector2D Position);
        FReply Finish(FVector2D Position);
        void ResetDrag();
        bool Wheel(double Delta);
        bool DismissSplit();
        bool IsChestOpen() const { return bChest; }
        bool DragValid() const { return Version == Layout().Version; }
    private:
        friend class SHotbar;
        bool CanBind(EEntry Item) const;
        TSharedRef<SWidget> BuildWindow();
        virtual FReply OnMouseWheel(const FGeometry&, const FPointerEvent&) override;
        TSharedRef<SWidget> ChestWindow();
        TSharedRef<SWidget> Actions();
        FReply Exchange(bool bDiscard);
        FReply Activate(int32 Index);
        FReply ConfirmDiscard();
        TSharedPtr<SButton> DropZone, DiscardZone;
        TSharedPtr<SWidget> Suit;
        int32 DiscardIndex = INDEX_NONE;
        int32 DiscardCount = 0;
        TSharedRef<SWidget> BuildIcon(EEntry Item);
        TSharedRef<SWidget> MakeTile(int32 Index);
        TSharedRef<SWidget> Art(EEntry Item, float Size);
        void FillGrid();
        bool Matches(EEntry Item) const;
        int32 Hit(FVector2D Point) const;
        FReply Begin(int32 Index, const FPointerEvent& Mouse);
        FReply Close();
        FReply Move(int32 From, int32 To, int32 Amount, int32 Version);
        EEntry Held() const;
        const FGHBagLayout& Layout() const;
        FText Hint() const;

        TWeakObjectPtr<UGHInventoryComponent> Bag;
        SGHPlanetView* View = nullptr;
        FOnClicked OnClose;
        TStrongObjectPtr<UTexture2D> Atlas;
        TArray<FSlateBrush> Icons;
        TSharedPtr<SGHMovableWindow> Window;
        TSharedPtr<SUniformGridPanel> Grid;
        TSharedPtr<SVerticalBox> Left, Right;
        TSharedPtr<SWidget> Hand;
        TSharedPtr<SBorder> Tiles[Total];
        EPage Tab = EPage::All;
        int32 Version = -1;
        int32 Selected = INDEX_NONE;
        FText Message;
        bool bChest = false;
        int32 Source = INDEX_NONE, Hover = INDEX_NONE;
        bool bCarrying = false, bPartial = false;
        int32 Amount = 0;
        FVector2D Start = FVector2D::ZeroVector, Pointer = FVector2D::ZeroVector;
        void Adjust(double Delta);
    };
}
