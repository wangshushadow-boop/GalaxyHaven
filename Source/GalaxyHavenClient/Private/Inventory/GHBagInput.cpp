#include "Inventory/SGHFieldPack.h"
#include "Inventory/SGHHotbar.h"
#include "Inventory/GHInventoryComponent.h"
#include "Galaxy/GHChartStyle.h"
#include "Galaxy/SGHMovableWindow.h"
#include "Planet/SGHPlanetView.h"
#include "Planet/GHPlanetCharacter.h"
#include "Framework/Application/SlateApplication.h"
#include "GameFramework/PlayerController.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Text/STextBlock.h"

namespace GH::Pack
{
    const FGHBagLayout& SFieldPack::Layout() const
    {
        static const FGHBagLayout Empty;
        return Bag.IsValid() ? Bag->GetSnapshot().Layout : Empty;
    }

    bool SFieldPack::CanBind(EEntry Item) const
    {
        if (!DragValid() || bChest || bPartial || bCarrying || !FHotbar::Accepts(Item)) return false;
        if (CatalogTemplate(Item)) return Tab == EPage::Building && Source == INDEX_NONE;
        const auto& Now = Layout();
        return Now.IsBagSlot(Source) && Tiles[Source] && Now.Slots[Source].Count > 0 &&
            Now.Slots[Source].Item() == Item;
    }

    EEntry SFieldPack::Held() const
    {
        if (View) return View->HeldEntry();
        auto* PC = Bag.IsValid() ? Cast<APlayerController>(Bag->GetOwner()) : nullptr;
        auto* Pawn = PC ? PC->GetPawn<AGHPlanetCharacter>() : nullptr;
        return Pawn ? EEntry(Pawn->Hands().HeldEntry()) : EEntry::Empty;
    }

    int32 SFieldPack::HeldSlot() const
    {
        const EEntry Entry = Held();
        if (Entry == EEntry::Empty) return INDEX_NONE;
        return Layout().Slots.IndexOfByPredicate([Entry](const FGHBagSlot& Cell)
        {
            return Cell.Count > 0 && Cell.Item() == Entry;
        });
    }

    void SFieldPack::SelectSlot(int32 Index, EEntry Template)
    {
        Selected = Index;
        if (bChest) return;
        Memory->Tab = Tab;
        Memory->Index = Index;
        const auto& Slots = Layout().Slots;
        Memory->Item = Slots.IsValidIndex(Index) ? Slots[Index].Item() : Template;
        Memory->Instance = Slots.IsValidIndex(Index) ? Slots[Index].InstanceId : 0;
    }

    void SFieldPack::RestoreSelection()
    {
        // 整理或穿戴会改变格号。装备按实例找回，材料优先保留原堆，再找同类剩余堆。
        Selected = Memory->Index;
        if (Selected == INDEX_NONE) return;
        const auto& Slots = Layout().Slots;
        const auto Same = [this](const FGHBagSlot& Cell)
        {
            return Cell.Count > 0 && Cell.Item() == Memory->Item && Cell.InstanceId == Memory->Instance;
        };
        if (!Slots.IsValidIndex(Selected) || !Same(Slots[Selected]))
            SelectSlot(Slots.IndexOfByPredicate(Same));
    }

    void SFieldPack::Open(EPage Page)
    {
        ResetDrag();
        NoticeUntil = 0;
        LastNotice = FText::GetEmpty();
        bChest = Page == EPage::Chest;
        Tab = bChest || Page == EPage::Resume ? Memory->Tab : Page;
        if (Tab != Memory->Tab) SelectSlot(INDEX_NONE);
        Message = FText::GetEmpty();
        FillGrid();
    }

    FReply SFieldPack::Close()
    {
        if (View) return View->ToggleBag();
        ResetDrag();
        return OnClose.IsBound() ? OnClose.Execute() : FReply::Handled();
    }

    void SFieldPack::Tick(const FGeometry&, double, float)
    {
        if (!DragValid())
        {
            if (View && View->PressedEntry) View->AbortEntryDrag();
            ResetDrag();
            FillGrid();
        }
        if (bChest && (!Bag.IsValid() || !Bag->CanAccessChest())) bChest = false;
        if (HandPreview != Held())
        {
            HandPreview = Held();
            if (HoveredTile.Pin() == Hand || (bMenu && IsHandItem(MenuItem))) HidePopup();
        }
        if (bCarrying && Layout().Slots.IsValidIndex(Source))
            ShowDrag(FSlateApplication::Get().GetCursorPos(),Layout().Slots[Source].Item());
        const FText Current = Notice();
        if (!Current.EqualTo(LastNotice))
        {
            LastNotice = Current;
            NoticeUntil = Current.IsEmpty() ? 0. : FPlatformTime::Seconds() + 2.8;
        }
        UpdateHover();
    }

    bool SFieldPack::IsTileVisible(int32 Index) const
    {
        // 打开箱子后下方网格被隐藏，已穿戴背包也在该网格内。
        return Tiles[Index] && (!bChest || (IsWearSlot(Index) && Index != WearSlot(EEntry::Pack)));
    }

    int32 SFieldPack::Hit(FVector2D Point) const
    {
        for (int32 I = 0; I < Total; ++I)
        {
            if (!IsTileVisible(I)) continue;
            if (Tiles[I]->GetCachedGeometry().IsUnderLocation(Point)) return I;
        }
        return INDEX_NONE;
    }

    int32 SFieldPack::BlankAt(FVector2D Point) const
    {
        if (bChest) return INDEX_NONE;
        return Blanks.IndexOfByPredicate([Point](const TSharedPtr<SBorder>& Tile) {
            return Tile && Tile->GetCachedGeometry().IsUnderLocation(Point);
        });
    }

    void SFieldPack::ResetDrag()
    {
        HidePopup();
        ShowDrag(FVector2D::ZeroVector,EEntry::Empty);
        Source = Hover = INDEX_NONE;
        bPartial = bCarrying = false;
        Amount = 0;
    }

    bool SFieldPack::DismissSplit()
    {
        if (!bCarrying && !bMenu) return false;
        ResetDrag();
        return true;
    }

    FReply SFieldPack::Begin(int32 Index, const FPointerEvent& Mouse)
    {
        const bool bRight = Mouse.GetEffectingButton() == EKeys::RightMouseButton;
        if (bRight && DismissSplit()) return FReply::Handled();
        if (!bRight && Mouse.GetEffectingButton() != EKeys::LeftMouseButton) return FReply::Unhandled();
        HidePopup();
        if (Version != Layout().Version || !Layout().Slots.IsValidIndex(Index) || (bChest && !IsTileVisible(Index))) return FReply::Handled();
        const auto& Cell = Layout().Slots[Index];
        Message = FText::GetEmpty();
        if (View) View->BagNotice = FText::GetEmpty();
        if (Bag.IsValid()) Bag->DropFeedback = FText::GetEmpty();
        if (bRight) return Cell.Count ? OpenMenu(Cell.Item(),Index,Mouse) : FReply::Handled();
        if (bCarrying)
        {
            if (Source == Index)
            {
                if (Mouse.IsControlDown()) Adjust(1);
                else if (Mouse.IsShiftDown()) Amount = FMath::Max(1,Amount / 2);
                else ResetDrag();
                return FReply::Handled();
            }
            if (!Cell.Count || Cell.Type == Layout().Slots[Source].Type)
            {
                const auto Reply = Move(Source,Index,Amount,Version);
                ResetDrag();
                return Reply;
            }
            Message = INVTEXT("请选择空格或同类材料");
            return FReply::Handled();
        }
        if (!Cell.Count)
        {
            SelectSlot(INDEX_NONE);
            return FReply::Handled();
        }
        Source = Index;
        Start = Pointer = Mouse.GetScreenSpacePosition();
        bPartial = Cell.Count > 1 && (Mouse.IsShiftDown() || Mouse.IsControlDown());
        Amount = bPartial ? (Mouse.IsControlDown() ? 1 : Cell.Count / 2) : Cell.Count;
        return View ? View->PressEntry(Cell.Item(),Mouse) :
            FReply::Handled().SetUserFocus(SharedThis(this)).CaptureMouse(SharedThis(this));
    }

    bool SFieldPack::ValidSelection(EEntry Item, int32 Count) const
    {
        if (!Bag.IsValid() || !DragValid() || Count <= 0) return false;
        if (Selected == INDEX_NONE)
            return View && Tab == EPage::Building && CatalogTemplate(Item) && Memory->Item == Item;
        if (!Layout().Slots.IsValidIndex(Selected)) return false;
        const auto& Slot = Layout().Slots[Selected];
        return Slot.Item() == Item && Slot.Count >= Count;
    }

    FReply SFieldPack::DoubleClick(int32 Index, EEntry Item, const FPointerEvent& Mouse)
    {
        if (Mouse.GetEffectingButton() != EKeys::LeftMouseButton) return FReply::Unhandled();
        // Slate 将第二次按下派发为双击。拆分时仍按普通点击处理，不能触发使用。
        if (bCarrying || Mouse.IsShiftDown() || Mouse.IsControlDown())
            return Index != INDEX_NONE ? Begin(Index,Mouse) : FReply::Handled();
        if (bMenu || Source != INDEX_NONE || Selected != Index || !ValidSelection(Item,1))
            return FReply::Handled();
        return UseSelected(Item);
    }

    FReply SFieldPack::UseSelected(EEntry Item)
    {
        HidePopup();
        if (View && Item == Held()) return View->UseEntry(EEntry::Empty);
        if (View && CatalogTemplate(Item)) return View->UseEntry(Item);
        return Activate(Selected);
    }

    bool SFieldPack::MovePointer(FVector2D Position)
    {
        Pointer = Position;
        if (View && View->PressedEntry && (View->DragDesign.IsDesign() || CatalogTemplate(*View->PressedEntry)))
            return (Pointer - View->PressPoint).SizeSquared() > 64 && !Window->Contains(Position);
        if (Version != Layout().Version || !Layout().Slots.IsValidIndex(Source)) return false;
        Hover = Hit(Position);
        // 只有整堆离开窗口才切入场景，已拆出的材料永远不会误触施工。
        return View && !bPartial && Draggable(Layout().Slots[Source].Item()) &&
            (Pointer-Start).SizeSquared() > 64 && !Window->Contains(Position);
    }

    FReply SFieldPack::Move(int32 From, int32 To, int32 Count, int32 Expected, int32 Blank)
    {
        const auto Release = FReply::Handled().ReleaseMouseCapture();
        if (!Bag.IsValid() || !Layout().Slots.IsValidIndex(From) || Layout().Version != Expected) return Release;
        const auto& A = Layout().Slots[From];
        if (Tab != EPage::All && !bChest && (Blank != INDEX_NONE || Layout().IsBagSlot(To)))
        {
            auto& Page = Memory->Pages[int32(Tab)];
            if (Page.Version != Expected || (Blank != INDEX_NONE &&
                (!Page.Positions.IsValidIndex(Blank) || Page.Positions[Blank].Index != INDEX_NONE))) return Release;

            // 整堆在分类内自由换位，不交换其他页的物品。同种材料叠放仍需服务端合并。
            if (!IsWearSlot(From) && Count == A.Count &&
                (Blank != INDEX_NONE || (Layout().Slots[To].Count && Layout().Slots[To].Type != A.Type)))
            {
                if (Page.Relocate(From,To,Blank)) FillGrid();
                return Release;
            }
            if (Blank != INDEX_NONE)
            {
                if (Category(A.Item()) != Tab)
                {
                    Message = INVTEXT("请在全部或装备页卸下装备");
                    return Release;
                }
                // 拆堆或卸装会新增背包占用。只向服务端请求真实空位，绝不覆盖其他分类。
                To = Layout().FreeSlot();
            }
        }
        if (!Layout().Slots.IsValidIndex(To))
        {
            Message = INVTEXT("背包已满，请先腾出一个实际空位");
            return Release;
        }
        const auto& B = Layout().Slots[To];
        if ((IsWearSlot(To) && WearSlot(A.Item()) != To) || (IsWearSlot(From) && B.Count))
        {
            Message = INVTEXT("请放到空格或对应装备位");
            return Release;
        }
        if (Count < A.Count && B.Count && A.Type != B.Type)
        {
            Message = INVTEXT("请选择空格或同类材料");
            return Release;
        }
        if (Blank != INDEX_NONE || IsWearSlot(From) || IsWearSlot(To))
        {
            auto Preview = Layout();
            if (!Preview.Move(From,To,Count,Expected))
            {
                Message = INVTEXT("背包空间不足或目标位置不可用");
                return Release;
            }
            if (Blank != INDEX_NONE)
            {
                // 只预留显示位置，收到带相同实例号的库存快照后才绘制新物品。
                Memory->Pages[int32(Tab)].Positions[Blank] = {A.Item(),Preview.Slots[To].InstanceId,INDEX_NONE};
            }
        }
        Bag->ServerMove(From,To,Count,Expected);
        return Release;
    }

    FReply SFieldPack::Finish(FVector2D Position)
    {
        const auto Release = FReply::Handled().ReleaseMouseCapture();
        if (Version != Layout().Version || !Layout().Slots.IsValidIndex(Source))
        {
            ResetDrag();
            return Release;
        }
        const int32 From = Source, To = Hit(Position), Count = Amount;
        const auto Item = Layout().Slots[From].Item();
        // 单击只选择。越过拖动阈值后，松手才允许换位、穿戴或使用。
        if ((Position-Start).SizeSquared() <= 64)
        {
            if (From == To) SelectSlot(From);
            if (bPartial && From == To) bCarrying = true;
            else ResetDrag();
            return Release;
        }
        ResetDrag();
        if (To != INDEX_NONE && To != From) return Move(From,To,Count,Version);
        if (const int32 Blank = BlankAt(Position); Blank != INDEX_NONE)
            return Move(From,INDEX_NONE,Count,Version,Blank);
        if (View && Count == Layout().Slots[From].Count && (Suit->GetCachedGeometry().IsUnderLocation(Position) ||
            (IsHandItem(Item) && Hand->GetCachedGeometry().IsUnderLocation(Position))))
            return Activate(From);
        return Release;
    }

    FReply SFieldPack::Activate(int32 From)
    {
        const auto Release = FReply::Handled().ReleaseMouseCapture();
        const auto Item = Layout().Slots[From].Item();
        if (WearSlot(Item) != INDEX_NONE)
            return Move(From,IsWearSlot(From) ? Layout().FreeSlot() : WearSlot(Item),1,Version);
        if (!View) return Release;
        if (MaterialIndex(Item) != Inventory::ResourceCount && Item != EEntry::Soil && !MaterialForEntry(Item))
        {
            Message = INVTEXT("加工材料可用于制作、存放和交易");
            return Release;
        }
        if (Item == EEntry::Soil && !Layout().Has(EEntry::Fill))
        {
            Message = FText::Format(INVTEXT("请先拾取{0}"),Label(EEntry::Fill));
            return Release;
        }
        if (Item == EEntry::Chest)
        {
            if (Bag->CanAccessChest()) bChest = true;
            else if (Bag->HasChest()) Message = INVTEXT("请靠近已建造的私人箱子");
            else
            {
                SelectSlot(From);
                const int32 Cost = Bag->ChestCost();
                if (Bag->GetSnapshot().Quantity(Inventory::Wood) >= Cost)
                    Bag->ServerBuildChest(Bag->GetSnapshot().Revision,Cost);
                else Message = FText::Format(INVTEXT("建造箱子需要 {0} 份木材"),Cost);
            }
            return Release;
        }
        return View->UseEntry(Item);
    }

    void SFieldPack::Adjust(double Delta)
    {
        if (!Layout().Slots.IsValidIndex(Source)) return;
        const int32 TotalCount = Layout().Slots[Source].Count;
        Amount = int32(FMath::Clamp<int64>(int64(Amount)+(Delta > 0 ? 1 : -1),1,FMath::Max(1,TotalCount-1)));
    }

    bool SFieldPack::Wheel(double Delta)
    {
        if (!bPartial || Delta == 0) return false;
        Adjust(Delta);
        return true;
    }

    FReply SFieldPack::OnMouseWheel(const FGeometry&, const FPointerEvent& Mouse)
    {
        return Wheel(Mouse.GetWheelDelta()) ? FReply::Handled() : FReply::Unhandled();
    }

    FReply SFieldPack::OnMouseMove(const FGeometry&, const FPointerEvent& Mouse)
    {
        if (!HasMouseCapture() && !bCarrying) return FReply::Unhandled();
        MovePointer(Mouse.GetScreenSpacePosition());
        if (!View && !bCarrying && Layout().Slots.IsValidIndex(Source))
            ShowDrag(Pointer,(Pointer-Start).SizeSquared() > 64 ? Layout().Slots[Source].Item() : EEntry::Empty);
        return FReply::Handled();
    }

    FReply SFieldPack::OnMouseButtonUp(const FGeometry&, const FPointerEvent& Mouse)
    {
        return HasMouseCapture() && Mouse.GetEffectingButton() == EKeys::LeftMouseButton ?
            Finish(Mouse.GetScreenSpacePosition()) : FReply::Unhandled();
    }

    FReply SFieldPack::OnKeyDown(const FGeometry&, const FKeyEvent& Event)
    {
        if (Event.GetKey() == EKeys::Escape || Event.GetKey() == EKeys::Tab || Event.GetKey() == EKeys::I)
            return DismissSplit() ? FReply::Handled() : Close();
        return FReply::Unhandled();
    }

    TSharedRef<SWidget> SFieldPack::DragLayer()
    {
        const auto Layer = SNew(SOverlay).Visibility(EVisibility::HitTestInvisible)
            + SOverlay::Slot().HAlign(HAlign_Center).VAlign(VAlign_Center)
            [SAssignNew(DragIcon,SBox).Tag("BagDragIcon")];
        DragRoot = Layer;
        return Layer;
    }

    void SFieldPack::ShowDrag(FVector2D Point, EEntry Item)
    {
        if (!DragIcon) return;
        if (DragItem != Item)
        {
            DragItem = Item;
            if (Item == EEntry::Empty) DragIcon->SetContent(SNullWidget::NullWidget);
            else
            {
                auto Visual = SNew(SOverlay);
                Visual->AddSlot().HAlign(HAlign_Center).VAlign(VAlign_Center)[Art(Item,49.f)];
                if (bPartial)
                    Visual->AddSlot().HAlign(HAlign_Right).VAlign(VAlign_Bottom)
                    [
                        SNew(SBorder).BorderImage(ChartStyle::Frame()).Padding(4,0)
                        [SNew(STextBlock).ColorAndOpacity(ChartStyle::Gold)
                            .Font(FCoreStyle::GetDefaultFontStyle("Bold",11))
                            .Text_Lambda([this]{ return FText::AsNumber(Amount); })]
                    ];
                DragIcon->SetContent(Visual);
            }
        }
        if (Item == EEntry::Empty) return;
        // 图标由 Slate 居中排版，从拖动层中心平移到鼠标，不依赖图标尺寸或窗口缩放。
        const auto& Geo = DragRoot->GetCachedGeometry();
        const FVector2f Local(Geo.AbsoluteToLocal(Point));
        DragIcon->SetRenderTransform(FSlateRenderTransform(Local - FVector2f(Geo.GetLocalSize()) * .5f));
    }
}
