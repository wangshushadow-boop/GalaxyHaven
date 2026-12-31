#include "UI/Inventory/SGHFieldPack.h"
#include "Planet/GHPlanetCatalog.h"
#include "Home/GHHome.h"
#include "UI/Inventory/GHItemControls.h"
#include "UI/Inventory/GHHotbar.h"
#include "Inventory/GHInventoryComponent.h"
#include "UI/GHUIStyle.h"
#include "UI/SGHMovableWindow.h"
#include "Planet/GHPlanetCharacter.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Application/SlateUser.h"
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
        return !bChest && DragValid() && Drag.CanBind(Item, Layout()) && Tiles[Drag.Source];
    }

    void SFieldPack::DropOnHotbar()
    {
        if (!Bindings || !Bindings->IsTarget()) return;
        if (CanBind(Drag.Item) && Bindings->BindTarget(FBinding{Drag.Item}, Layout())) return;
        Notify(Bindings->TargetIndex() == INDEX_NONE ? INVTEXT("请拖到快捷格内") :
            INVTEXT("可绑定手持工具、武器，或从建造面板拖入方材和组合"));
    }

    void SFieldPack::Notify(FText Text)
    {
        if (!Text.IsEmpty()) LastNotice = FText::GetEmpty();
        Message = MoveTemp(Text);
    }

    void SFieldPack::OnChestResult(EGHResult Result)
    {
        if (bChest) return;
        if (Result == EGHResult::Success) Notify(INVTEXT("箱子已建好，靠近后按 E 打开"));
        else if (Result == EGHResult::Blocked) Notify(INVTEXT("建造失败，请检查附近是否有平整空地"));
        else Notify(Interaction::Failure(Interaction::EVerb::OpenChest, Result));
    }

    void SFieldPack::OnTransferResult(uint8 Item, int32 Moved, EGHResult Result)
    {
        if (!bChest) return;
        Notify(Moved && Item < Inventory::MaterialCount() ?
            FText::FromString(FString::Printf(TEXT("已转移 %d 份%s"), Moved, Inventory::MaterialName(Item))) :
            Interaction::Failure(Interaction::EVerb::OpenChest, Result));
    }

    TSharedRef<SWidget> SFieldPack::InputTarget()
    {
        const auto Owner = Surface.Pin();
        return Owner ? Owner.ToSharedRef() : AsShared();
    }

    bool SFieldPack::CanContinueDrag()
    {
        // 松键可能被其他控件消费。没有收到落点时只取消，不能按当前光标位置提交操作。
        return DragValid() && InputTarget()->HasMouseCapture() &&
            FSlateApplication::Get().GetPressedMouseButtons().Contains(EKeys::LeftMouseButton);
    }

    EEntry SFieldPack::Held() const
    {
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
        if (!bChest) Memory->Select(Tab, Layout(), Index, Template);
    }

    void SFieldPack::Open(EPage Page)
    {
        ResetDrag();
        NoticeUntil = 0;
        LastNotice = FText::GetEmpty();
        bChest = Page == EPage::Chest;
        Chest = {};
        Tab = bChest || Page == EPage::Resume ? Memory->Tab : Page;
        if (Tab != Memory->Tab) SelectSlot(INDEX_NONE);
        Message = FText::GetEmpty();
        FillGrid();
    }

    void SFieldPack::Tick(const FGeometry&, double, float)
    {
        // 星图由背包自己捕获。拆堆后随光标搬运不要求继续按住左键。
        if (Drag.Pressed() && !Surface.IsValid() && !CanContinueDrag())
        {
            ResetDrag();
            if (HasMouseCapture())
                FSlateApplication::Get().GetCursorUser()->ReleaseCapture(FSlateApplication::CursorPointerIndex);
        }
        if (!CurrentGrid())
        {
            // 地表拥有鼠标捕获和场景预览，等它先取消本次拖拽，再更新格位。
            if (Surface.IsValid() && Drag.Pressed()) return;
            ResetDrag();
            FillGrid();
        }
        if (bChest && Bag.IsValid())
        {
            const auto Option = Bag->ChestOption(&Chest);
            bChest = Option.Available();
            if (!bChest) Notify(Interaction::Failure(Option.Verb, Option.Status()));
        }
        else bChest = false;
        if (HandPreview != Held())
        {
            HandPreview = Held();
            if (HoveredTile.Pin() == Hand || (bMenu && IsHandItem(MenuItem))) HidePopup();
        }
        if (Drag.Carrying() && Layout().Slots.IsValidIndex(Drag.Source))
            ShowDrag(FSlateApplication::Get().GetCursorPos(),Layout().Slots[Drag.Source].Item());
        if (!bChest && !bMenu && !Drag.Active() && Bag.IsValid())
        {
            if (Bag->ConsumeDropFailure(EGHDropSource::Bag)) Notify(INVTEXT("物品或位置已变化，操作未完成"));
            switch (Bag->ConsumeMoveFailure())
            {
            case EGHResult::Blocked: Notify(INVTEXT("当前动作无法换装，请稍后再试")); break;
            case EGHResult::Stale: Notify(INVTEXT("格位已变化，请重新选择物品")); break;
            case EGHResult::InventoryLimit: Notify(INVTEXT("本局可用库存操作次数不足")); break;
            case EGHResult::DeliveryBlocked: Notify(INVTEXT("请先移出材料，为工单成品或退料留出空间")); break;
            case EGHResult::NoRoom: Notify(INVTEXT("背包空间不足，请先整理或存放物品")); break;
            case EGHResult::Invalid: Notify(INVTEXT("目标格位不可用，请重新选择")); break;
            default: break;
            }
        }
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
        return Tiles[Index] && (!bChest || (IsWearSlot(Index) && Index != BackSlot));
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
        if (Bindings && Drag.Active()) Bindings->ClearTarget();
        HidePopup();
        ShowDrag(FVector2D::ZeroVector,EEntry::Empty);
        Drag = {};
    }

    bool SFieldPack::DismissSplit()
    {
        if (!Drag.Carrying() && !bMenu) return false;
        ResetDrag();
        return true;
    }

    FReply SFieldPack::Begin(int32 Index, const FPointerEvent& Mouse)
    {
        const bool bRight = Mouse.GetEffectingButton() == EKeys::RightMouseButton;
        if (bRight && DismissSplit()) return FReply::Handled();
        if (!bRight && Mouse.GetEffectingButton() != EKeys::LeftMouseButton) return FReply::Unhandled();
        HidePopup();
        if (!DragValid() || !Layout().Slots.IsValidIndex(Index) || (bChest && !IsTileVisible(Index))) return FReply::Handled();
        const auto& Cell = Layout().Slots[Index];
        Notify(FText::GetEmpty());
        if (bRight) return Cell.Count ? OpenMenu(Cell.Item(),Index,Mouse) : FReply::Handled();
        if (Drag.Carrying())
        {
            if (Drag.Source == Index)
            {
                if (Mouse.IsControlDown()) Wheel(1);
                else if (Mouse.IsShiftDown()) Drag.SetAmount(Drag.Amount / 2, Layout());
                else ResetDrag();
                return FReply::Handled();
            }
            if (!Cell.Count || Cell.Type == Layout().Slots[Drag.Source].Type)
            {
                const auto Reply = Move(Drag.Source,Index,Drag.Amount,Version);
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
        if (Drag.Pressed()) return FReply::Handled();
        Drag.Begin(Index, Cell, Mouse.GetScreenSpacePosition(), Mouse.IsShiftDown(), Mouse.IsControlDown());
        const auto Target = InputTarget();
        return FReply::Handled().SetUserFocus(Target).CaptureMouse(Target);
    }

    bool SFieldPack::ValidSelection(EEntry Item, int32 Count) const
    {
        if (!Bag.IsValid() || !DragValid() || Count <= 0) return false;
        if (!Layout().Slots.IsValidIndex(Selected)) return false;
        const auto& Slot = Layout().Slots[Selected];
        return Slot.Item() == Item && Slot.Count >= Count;
    }

    FReply SFieldPack::DoubleClick(int32 Index, EEntry Item, const FPointerEvent& Mouse)
    {
        if (Mouse.GetEffectingButton() != EKeys::LeftMouseButton) return FReply::Unhandled();
        // Slate 将第二次按下派发为双击。拆分时仍按普通点击处理，不能触发使用。
        if (Drag.Carrying() || Mouse.IsShiftDown() || Mouse.IsControlDown())
            return Index != INDEX_NONE ? Begin(Index,Mouse) : FReply::Handled();
        if (bMenu || Drag.Active() || Selected != Index || !ValidSelection(Item,1))
            return FReply::Handled();
        return UseSelected(Item);
    }

    FReply SFieldPack::UseSelected(EEntry Item)
    {
        HidePopup();
        if (OnUse.IsBound() && Item == Held()) return OnUse.Execute(EEntry::Empty);
        return Activate(Selected);
    }

    void SFieldPack::MovePointer(FVector2D Position, bool bOverBar)
    {
        if (!DragValid() || !Layout().Slots.IsValidIndex(Drag.Source)) return;
        Drag.Move(Position, Hit(Position), Surface.IsValid() && !Window->Contains(Position), bOverBar);
        ShowDrag(Position, Drag.Carrying() || (Drag.Moved() && !Drag.Pulling()) ? Drag.Item : EEntry::Empty);
    }

    FReply SFieldPack::Move(int32 From, int32 To, int32 Count, int32 Expected, int32 Blank)
    {
        const auto Release = FReply::Handled().ReleaseMouseCapture();
        if (!Bag.IsValid()) return Release;
        FSlotMove Request{From, To, Count, Expected, Blank};
        switch (Request.Prepare(Layout(), bChest ? EPage::Chest : Tab, *Memory))
        {
        case FSlotMove::EResult::Rejected:
            if (!Request.Message.IsEmpty()) Notify(MoveTemp(Request.Message));
            break;
        case FSlotMove::EResult::Reordered: FillGrid(); break;
        case FSlotMove::EResult::Submit: Bag->ServerMove(Viewer, From, Request.To, Count, Expected); break;
        }
        return Release;
    }

    FReply SFieldPack::Finish(FVector2D Position)
    {
        const auto Release = FReply::Handled().ReleaseMouseCapture();
        if (!DragValid() || !Layout().Slots.IsValidIndex(Drag.Source))
        {
            ResetDrag();
            return Release;
        }
        const int32 From = Drag.Source, To = Hit(Position), Count = Drag.Amount;
        const auto Item = Layout().Slots[From].Item();
        // 单击只选择。越过拖动阈值后，松手才允许换位、穿戴或使用。
        Drag.Move(Position, To, false, false);
        if (!Drag.Moved())
        {
            if (From == To) SelectSlot(From);
            if (Drag.Partial() && From == To) Drag.Carry(From, Item, Count, Position);
            else ResetDrag();
            return Release;
        }
        ResetDrag();
        if (To != INDEX_NONE && To != From) return Move(From,To,Count,Version);
        if (const int32 Blank = BlankAt(Position); Blank != INDEX_NONE)
            return Move(From,INDEX_NONE,Count,Version,Blank);
        if (OnUse.IsBound() && Count == Layout().Slots[From].Count && (Suit->GetCachedGeometry().IsUnderLocation(Position) ||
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
        if (!OnUse.IsBound()) return Release;
        if (MaterialIndex(Item) != Inventory::ResourceCount && Item != EEntry::Soil)
        {
            Notify(INVTEXT("材料可存入私人箱子，或在营地查看可用配方"));
            return Release;
        }
        if (Item == EEntry::Soil && !Layout().Has(EEntry::Fill))
        {
            Message = FText::Format(INVTEXT("请先拾取{0}"),Label(EEntry::Fill));
            return Release;
        }
        if (Item == EEntry::Chest)
        {
            if (!Planet::CanBuild(*Bag->GetWorld()))
            {
                Notify(INVTEXT("公共星球不开放私人箱子"));
                return Release;
            }
            if (!Home::Allowed(*Bag->GetOwner(), EGHHomeRight::Manage))
            {
                Notify(INVTEXT("只有家园主人可以放置或使用私人箱子"));
                return Release;
            }
            const auto Option = Bag->ChestOption(&Chest);
            if (Option.Available())
            {
                bChest = true;
                Notify(FText::GetEmpty());
            }
            else if (Bag->HasChest()) Notify(Interaction::Failure(Option.Verb, Option.Status()));
            else
            {
                SelectSlot(From);
                const int32 Cost = Bag->ChestCost();
                if (Bag->GetSnapshot().Quantity(Inventory::Wood) >= Cost)
                    Bag->ServerBuildChest(Viewer, Bag->GetSnapshot().Revision, Cost);
                else Notify(FText::Format(INVTEXT("建造箱子需要 {0} 份木材"),Cost));
            }
            return Release;
        }
        return OnUse.Execute(Item);
    }

    bool SFieldPack::Wheel(double Delta)
    {
        return DragValid() && Delta != 0 && Drag.SetAmount(int64(Drag.Amount) + (Delta > 0 ? 1 : -1), Layout());
    }

    FReply SFieldPack::OnMouseWheel(const FGeometry&, const FPointerEvent& Mouse)
    {
        return Wheel(Mouse.GetWheelDelta()) ? FReply::Handled() : FReply::Unhandled();
    }

    FReply SFieldPack::OnMouseMove(const FGeometry&, const FPointerEvent& Mouse)
    {
        if (!HasMouseCapture() && !Drag.Carrying()) return FReply::Unhandled();
        MovePointer(Mouse.GetScreenSpacePosition());
        return FReply::Handled();
    }

    FReply SFieldPack::OnMouseButtonUp(const FGeometry&, const FPointerEvent& Mouse)
    {
        return HasMouseCapture() && Mouse.GetEffectingButton() == EKeys::LeftMouseButton ?
            Finish(Mouse.GetScreenSpacePosition()) : FReply::Unhandled();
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
                if (Drag.Partial())
                    Visual->AddSlot().HAlign(HAlign_Right).VAlign(VAlign_Bottom)
                    [
                        SNew(SBorder).BorderImage(UIStyle::Frame()).Padding(4,0)
                        [SNew(STextBlock).ColorAndOpacity(UIStyle::Gold)
                            .Font(FCoreStyle::GetDefaultFontStyle("Bold",11))
                            .Text_Lambda([this]{ return FText::AsNumber(Drag.Amount); })]
                    ];
                DragIcon->SetContent(Visual);
            }
        }
        if (Item != EEntry::Empty) MoveDragIcon(*DragRoot,*DragIcon,Point);
    }
}
