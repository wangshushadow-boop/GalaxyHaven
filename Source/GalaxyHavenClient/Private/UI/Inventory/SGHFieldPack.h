#pragma once

#include "UI/Inventory/GHFieldPack.h"
#include "Inventory/GHInventoryComponent.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Input/SButton.h"
#include "Engine/Texture2D.h"

class SBorder;
class SBox;
class SUniformGridPanel;
class SGHMovableWindow;
class UGHPlayerSettings;
class UTexture2D;

namespace GH::Pack
{
    class FHotbar;

    class SFieldPack : public SCompoundWidget
    {
    public:
        DECLARE_DELEGATE_RetVal_OneParam(FReply, FUseEntry, EEntry);
        SLATE_BEGIN_ARGS(SFieldPack) {}
            SLATE_ARGUMENT(TWeakPtr<SWidget>, Surface)
            SLATE_ARGUMENT(TSharedPtr<FHotbar>, Bindings)
            SLATE_EVENT(FUseEntry, OnUse)
            SLATE_EVENT(FOnClicked, OnClose)
        SLATE_END_ARGS()
        void Construct(const FArguments&, TWeakObjectPtr<UGHInventoryComponent> Inventory,
            TSharedRef<FPackMemory> InMemory, UGHPlayerSettings* InPreferences);
        virtual void Tick(const FGeometry&, double, float) override;
        virtual FReply OnMouseButtonUp(const FGeometry&, const FPointerEvent&) override;
        virtual FReply OnMouseMove(const FGeometry&, const FPointerEvent&) override;
        virtual void OnMouseCaptureLost(const FCaptureLostEvent&) override { if (!Drag.Carrying()) ResetDrag(); }
        // 星图由根布局分派快捷键，地表由角色视图保留移动键和松键映射。
        virtual bool SupportsKeyboardFocus() const override { return !Surface.IsValid(); }
        TSharedRef<SWidget> DragLayer();
        FText HotbarLabel(int32 Slot) const;

        void Open(EPage Page = EPage::Resume);
        const FBagDrag& DragState() const { return Drag; }
        bool CanContinueDrag();
        void MovePointer(FVector2D Position, bool bOverBar = false);
        FReply Finish(FVector2D Position);
        void ResetDrag();
        bool Wheel(double Delta);
        bool DismissSplit();
        bool IsChestOpen() const { return bChest; }
        bool BlocksHotbar() const { return bChest || bMenu || Drag.Active(); }
        bool DragValid() const { return Version != INDEX_NONE && CurrentGrid(); }
        bool CanBind(EEntry Item) const;
        void DropOnHotbar();
        void Notify(FText Text);
        const FGHBagLayout& Layout() const;
        TSharedRef<SWidget> Art(EEntry Item, float Size);
    private:
        TSharedRef<SWidget> InputTarget();
        void ShowDrag(FVector2D Point, EEntry Item);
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
        TSharedRef<SWidget> ItemInfo(EEntry Item, int32 Index);
        void UpdateHover();
        void ShowPopup(TSharedRef<SWidget> Content, bool bInteractive);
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
        bool CurrentGrid() const
        {
            return Version == LayoutVersion(Layout()) && (!Bag.IsValid() || Viewer == FGHActorIntent::From(Bag->GetOwner()));
        }
        void FillGrid();
        void SelectSlot(int32 Index, EEntry Template = EEntry::Empty);
        bool IsTileVisible(int32 Index) const;
        int32 Hit(FVector2D Point) const;
        int32 BlankAt(FVector2D Point) const;
        FReply Begin(int32 Index, const FPointerEvent& Mouse);
        FReply Move(int32 From, int32 To, int32 Amount, int32 Version, int32 Blank = INDEX_NONE);
        EEntry Held() const;
        int32 HeldSlot() const;
        FText Notice() const;
        void OnChestResult(EGHResult Result);
        void OnTransferResult(uint8 Item, int32 Moved, EGHResult Result);

        TWeakObjectPtr<UGHInventoryComponent> Bag;
        TWeakObjectPtr<UGHPlayerSettings> Preferences;
        TWeakPtr<SWidget> Surface;
        TSharedPtr<FHotbar> Bindings;
        FUseEntry OnUse;
        FOnClicked OnClose;
        TStrongObjectPtr<UTexture2D> Atlas;
        TArray<FSlateBrush> Icons;
        TSharedPtr<SGHMovableWindow> Window;
        TSharedPtr<SUniformGridPanel> Grid;
        TSharedPtr<SVerticalBox> Left, Right;
        TSharedPtr<SBorder> Hand;
        EEntry HandPreview = EEntry::Empty;
        TSharedPtr<SBorder> Tiles[Total];
        TArray<TSharedPtr<SBorder>> Blanks;
        EPage Tab = EPage::All;
        TSharedPtr<FPackMemory> Memory;
        FGHActorIntent Viewer;
        int32 Version = INDEX_NONE;
        int32 Selected = INDEX_NONE;
        FText Message;
        bool bChest = false;
        FGHChestPreview Chest;
        FBagDrag Drag;
    };
}
