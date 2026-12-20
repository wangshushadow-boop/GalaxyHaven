#include "Inventory/SGHFieldPack.h"
#include "Inventory/SGHHotbar.h"
#include "Inventory/GHInventoryComponent.h"
#include "Galaxy/GHChartStyle.h"
#include "Galaxy/SGHMovableWindow.h"
#include "Planet/SGHPlanetView.h"
#include "Planet/GHPlanetCharacter.h"
#include "Rendering/DrawElements.h"
#include "GameFramework/PlayerController.h"
#include "Widgets/Layout/SBorder.h"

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

    void SFieldPack::Open(EPage Page)
    {
        ResetDrag();
        Selected = INDEX_NONE;
        bChest = Page == EPage::Chest;
        Tab = bChest ? EPage::All : Page;
        Message = FText::GetEmpty();
        FillGrid();
    }

    FReply SFieldPack::Close()
    {
        ResetDrag();
        if (View) return View->ToggleBag();
        return OnClose.IsBound() ? OnClose.Execute() : FReply::Handled();
    }

    void SFieldPack::Tick(const FGeometry&, double, float)
    {
        if (!DragValid())
        {
            if (View && View->PressedEntry) View->AbortEntryDrag();
            ResetDrag();
            Selected = INDEX_NONE;
            FillGrid();
        }
        if (bChest && (!Bag.IsValid() || !Bag->CanAccessChest())) bChest = false;
    }

    int32 SFieldPack::Hit(FVector2D Point) const
    {
        for (int32 I = 0; I < Total; ++I)
        {
            if (!Tiles[I] || (bChest && !IsWearSlot(I))) continue;
            if (Tiles[I]->GetCachedGeometry().IsUnderLocation(Point)) return I;
        }
        return INDEX_NONE;
    }

    void SFieldPack::ResetDrag()
    {
        DiscardIndex = INDEX_NONE;
        Source = Hover = INDEX_NONE;
        bPartial = bCarrying = false;
        Amount = 0;
    }

    bool SFieldPack::DismissSplit()
    {
        if (!bCarrying && DiscardIndex == INDEX_NONE) return false;
        ResetDrag();
        return true;
    }

    FReply SFieldPack::Begin(int32 Index, const FPointerEvent& Mouse)
    {
        const bool bRight = Mouse.GetEffectingButton() == EKeys::RightMouseButton;
        if (bRight && DismissSplit()) return FReply::Handled();
        if (!bRight && Mouse.GetEffectingButton() != EKeys::LeftMouseButton) return FReply::Unhandled();
        DiscardIndex = INDEX_NONE;
        if (Version != Layout().Version || !Layout().Slots.IsValidIndex(Index) || (bChest && !IsWearSlot(Index))) return FReply::Handled();
        const auto& Cell = Layout().Slots[Index];
        Message = FText::GetEmpty();
        if (View) View->BagNotice = FText::GetEmpty();
        if (Bag.IsValid()) Bag->DropFeedback = FText::GetEmpty();
        if (bRight) return Cell.Count ? Activate(Index) : FReply::Handled();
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
        if (!Cell.Count) return FReply::Handled();
        Source = Index;
        Start = Pointer = Mouse.GetScreenSpacePosition();
        bPartial = Cell.Count > 1 && (Mouse.IsShiftDown() || Mouse.IsControlDown());
        Amount = bPartial ? (Mouse.IsControlDown() ? 1 : Cell.Count / 2) : Cell.Count;
        return View ? View->PressEntry(Cell.Item(),Mouse) :
            FReply::Handled().SetUserFocus(SharedThis(this)).CaptureMouse(SharedThis(this));
    }

    bool SFieldPack::MovePointer(FVector2D Position)
    {
        Pointer = Position;
        if (View && View->PressedEntry && CatalogTemplate(*View->PressedEntry))
            return (Pointer - View->PressPoint).SizeSquared() > 64 && !Window->Contains(Position);
        if (Version != Layout().Version || !Layout().Slots.IsValidIndex(Source)) return false;
        Hover = Hit(Position);
        // 只有整堆离开窗口才切入场景，已拆出的材料永远不会误触施工。
        return View && !bPartial && Draggable(Layout().Slots[Source].Item()) &&
            (Pointer-Start).SizeSquared() > 64 && !Window->Contains(Position);
    }

    FReply SFieldPack::Move(int32 From, int32 To, int32 Count, int32 Expected)
    {
        if (To == INDEX_NONE) Message = INVTEXT("没有空位，请先整理背包");
        else if (Bag.IsValid() && Layout().Version == Expected)
        {
            const auto& A = Layout().Slots[From];
            const auto& B = Layout().Slots[To];
            if ((IsWearSlot(To) && WearSlot(A.Item()) != To) || (IsWearSlot(From) && B.Count))
                Message = INVTEXT("请放到空格或对应装备位");
            else if (Count < A.Count && B.Count && A.Type != B.Type)
                Message = INVTEXT("请选择空格或同类材料");
            else if ((IsWearSlot(From) || IsWearSlot(To)) && !FGHBagLayout(Layout()).Move(From,To,Count,Expected))
                Message = INVTEXT("卸装后空间不足，请先腾出背包格");
            else Bag->ServerMove(From,To,Count,Expected);
        }
        return FReply::Handled().ReleaseMouseCapture();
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
        if (View && !bChest)
        {
            if (DropZone->GetCachedGeometry().IsUnderLocation(Position)) return Exchange(false);
            if (DiscardZone->GetCachedGeometry().IsUnderLocation(Position)) return Exchange(true);
        }
        const auto Item = Layout().Slots[From].Item();
        const bool bClick = (Position-Start).SizeSquared() <= 64 && From == To;
        if (bClick) Selected = From;
        if (bPartial && bClick)
        {
            bCarrying = true;
            return Release;
        }
        ResetDrag();
        if (!bClick)
        {
            if (To != INDEX_NONE && To != From) return Move(From,To,Count,Version);
            if (View && Count == Layout().Slots[From].Count && (Suit->GetCachedGeometry().IsUnderLocation(Position) ||
                (Hand->GetCachedGeometry().IsUnderLocation(Position) && IsHandItem(Item))))
                return Activate(From);
            return Release;
        }
        if (MaterialIndex(Item) != Inventory::ResourceCount) return Release;
        return Activate(From);
    }

    FReply SFieldPack::Activate(int32 From)
    {
        const auto Release = FReply::Handled().ReleaseMouseCapture();
        const auto Item = Layout().Slots[From].Item();
        if (WearSlot(Item) != INDEX_NONE)
            return Move(From,IsWearSlot(From) ? Layout().FreeSlot() : WearSlot(Item),1,Version);
        if (!View) return Release;
        if (MaterialIndex(Item) != Inventory::ResourceCount && Item > EEntry::Copper)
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
                Selected = From;
                const int32 Cost = Bag->ChestCost();
                if (Bag->GetSnapshot().Quantity(Inventory::Wood) >= Cost)
                    Bag->ServerBuildChest(Bag->GetSnapshot().Revision,Cost);
            }
            return Release;
        }
        return View->UseEntry(Item);
    }

    FReply SFieldPack::Exchange(bool bDiscard)
    {
        const int32 From = Source == INDEX_NONE ? Selected : Source;
        const auto Reply = FReply::Handled().ReleaseMouseCapture();
        if (!View || bChest || Version != Layout().Version || !Layout().Slots.IsValidIndex(From))
        {
            Message = INVTEXT("请先选择物品");
            return Reply;
        }
        const auto& Cell = Layout().Slots[From];
        const int32 N = Source == INDEX_NONE ? Cell.Count : Amount;
        ResetDrag();
        if (IsWearSlot(From) || Cell.Item() == Held()) Message = INVTEXT("请先卸下装备或按 X 收起工具");
        else if (!CanDrop(Cell.Item())) Message = INVTEXT("建造配方不能丢弃");
        else if (bDiscard && MaterialIndex(Cell.Item()) == Inventory::ResourceCount) Message = INVTEXT("工具和装备可丢下，不能永久废弃");
        else if (bDiscard)
        {
            DiscardIndex = From;
            DiscardCount = N;
        }
        else
        {
            Bag->ServerDrop(From,N,Version,false);
            Selected = INDEX_NONE;
            Message = FText::GetEmpty();
        }
        return Reply;
    }

    FReply SFieldPack::ConfirmDiscard()
    {
        if (Bag.IsValid() && Version == Layout().Version && DiscardIndex != INDEX_NONE)
            Bag->ServerDrop(DiscardIndex,DiscardCount,Version,true);
        ResetDrag();
        Selected = INDEX_NONE;
        return FReply::Handled();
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

    int32 SFieldPack::OnPaint(const FPaintArgs& Args,const FGeometry& Geo,const FSlateRect& Clip,
        FSlateWindowElementList& Out,int32 Layer,const FWidgetStyle& Style,bool Enabled) const
    {
        Layer = SCompoundWidget::OnPaint(Args,Geo,Clip,Out,Layer,Style,Enabled);
        if (Layout().Slots.IsValidIndex(Source) && (bPartial || (!View && (Start-Pointer).SizeSquared() > 64)))
        {
            const auto Item = Layout().Slots[Source].Item();
            const FString Value = FString::Printf(TEXT("%s  × %d"),*Label(Item).ToString(),Amount);
            FVector2f P = Geo.AbsoluteToLocal(Pointer) + FVector2f(14,16);
            P.X = FMath::Min(P.X,Geo.GetLocalSize().X-154);
            P.Y = FMath::Min(P.Y,Geo.GetLocalSize().Y-36);
            FSlateDrawElement::MakeBox(Out,++Layer,Geo.ToPaintGeometry(FVector2f(152,33),FSlateLayoutTransform(P)),
                ChartStyle::Frame());
            FSlateDrawElement::MakeText(Out,++Layer,Geo.ToPaintGeometry(FVector2f(148,30),FSlateLayoutTransform(P+FVector2f(9,6))),
                Value,FCoreStyle::GetDefaultFontStyle("Bold",12),ESlateDrawEffect::None,ChartStyle::Gold);
        }
        return Layer;
    }
}
