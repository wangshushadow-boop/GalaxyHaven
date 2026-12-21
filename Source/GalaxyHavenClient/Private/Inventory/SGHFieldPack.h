#pragma once

#include "Inventory/GHFieldPack.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Input/SButton.h"
#include "Engine/Texture2D.h"

class SBorder;
class SBox;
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
        // 地表背包沿用角色视图的按键映射，星图背包自行处理关闭键。
        virtual bool SupportsKeyboardFocus() const override { return View == nullptr; }
        TSharedRef<SWidget> DragLayer();
        void ShowDrag(FVector2D Point, EEntry Item);

        void Open(EPage Page = EPage::Resume);
        bool MovePointer(FVector2D Position);
        FReply Finish(FVector2D Position);
        void ResetDrag();
        bool Wheel(double Delta);
        bool DismissSplit();
        bool IsChestOpen() const { return bChest; }
        bool BlocksHotbar() const { return bChest || bMenu || bCarrying || bPartial || Source != INDEX_NONE; }
        bool DragValid() const { return Version == Layout().Version; }
    private:
        friend class SHotbar;
        bool CanBind(EEntry Item) const;
        TSharedRef<SWidget> BuildWindow();
        virtual FReply OnMouseWheel(const FGeometry&, const FPointerEvent&) override;
        TSharedRef<SWidget> ChestWindow();
        FReply Activate(int32 Index);
        FReply DoubleClick(int32 Index, EEntry Item, const FPointerEvent& Mouse);
        bool ValidSelection(EEntry Item, int32 Count) const;
        const TCHAR* PrimaryAction(EEntry Item, int32 Index) const;
        FReply UseSelected(EEntry Item);
        FReply OpenMenu(EEntry Item, int32 Index, const FPointerEvent& Mouse);
        TSharedRef<SWidget> ItemMenu(bool bConfirm);
        TSharedRef<SWidget> BindingMenu();
        TSharedRef<SWidget> ShapeButton(EEntry Item, int32 Index);
        TSharedRef<SWidget> ShapeMenu(EEntry Item);
        FReply ShowDesigns();
        TSharedRef<SWidget> ItemInfo(EEntry Item, int32 Index);
        void UpdateHover();
        void ShowPopup(TSharedRef<SWidget> Content, FVector2D Anchor, bool bInteractive);
        void HidePopup();
        FReply ClosePopup();
        FReply UseMenuItem();
        FReply SplitStack();
        FReply DropItem(bool bDiscard, bool bConfirm);
        bool ValidMenu() const;
        TSharedPtr<SBox> Popup;
        TSharedPtr<SWidget> DragRoot;
        TSharedPtr<SBox> DragIcon;
        EEntry DragItem = EEntry::Empty;
        TSharedPtr<SWidget> Suit;
        TMap<EEntry,TSharedPtr<SBorder>> Templates;
        TWeakPtr<SBorder> HoveredTile;
        double HoverSince = 0;
        bool bMenu = false;
        EEntry MenuItem = EEntry::Empty;
        int32 MenuAmount = 1;
        FVector2D MenuAnchor = FVector2D::ZeroVector;
        FText LastNotice;
        double NoticeUntil = 0;
        TSharedRef<SWidget> BuildIcon(EEntry Item);
        TSharedRef<SWidget> MakeTile(int32 Index, int32 Position = INDEX_NONE);
        TSharedRef<SWidget> MakeBlank(int32 Position);
        TSharedRef<SWidget> Art(EEntry Item, float Size);
        void FillGrid();
        void SelectSlot(int32 Index, EEntry Template = EEntry::Empty);
        void RestoreSelection();
        bool IsTileVisible(int32 Index) const;
        int32 Hit(FVector2D Point) const;
        int32 BlankAt(FVector2D Point) const;
        FReply Begin(int32 Index, const FPointerEvent& Mouse);
        FReply Close();
        FReply Move(int32 From, int32 To, int32 Amount, int32 Version, int32 Blank = INDEX_NONE);
        EEntry Held() const;
        int32 HeldSlot() const;
        const FGHBagLayout& Layout() const;
        FText Notice() const;

        TWeakObjectPtr<UGHInventoryComponent> Bag;
        SGHPlanetView* View = nullptr;
        FOnClicked OnClose;
        TStrongObjectPtr<UTexture2D> Atlas;
        TArray<FSlateBrush> Icons;
        TSharedPtr<SGHMovableWindow> Window;
        TSharedPtr<SUniformGridPanel> Grid, TemplateGrid;
        TSharedPtr<SVerticalBox> Left, Right;
        TSharedPtr<SBorder> Hand;
        EEntry HandPreview = EEntry::Empty;
        TSharedPtr<SBorder> Tiles[Total];
        TArray<TSharedPtr<SBorder>> Blanks;
        EPage Tab = EPage::All;
        TSharedPtr<FPackMemory> Memory;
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
