#include "UI/Surface/SGHPlanetView.h"
#include "UI/Building/GHBuildText.h"
#include "Planet/GHPlanetCharacter.h"
#include "UI/Building/SGHBlueprintPanel.h"
#include "Inventory/GHInventoryComponent.h"
#include "Inventory/GHItemCatalog.h"
#include "UI/Inventory/SGHFieldPack.h"
#include "UI/Inventory/SGHHotbar.h"
#include "GameFramework/PlayerController.h"

#define LOCTEXT_NAMESPACE "GHBagPlacement"

const GH::Pack::FBagDrag& SGHPlanetView::EntryDrag() const
{
    static const GH::Pack::FBagDrag Idle;
    const auto Pack = PackWidget.Pin();
    return Pack ? Pack->DragState() : Idle;
}

void SGHPlanetView::ResetEntryDrag()
{
    if (auto Pack = PackWidget.Pin()) Pack->ResetDrag();
    if (Hotbar) Hotbar->Model().ClearTarget();
}

// 布局版本可能在背包隐藏、指针静止时变化，此时没有鼠标事件可直接返回 FReply。
void SGHPlanetView::AbortEntryDrag()
{
    const auto Reply = CancelEntry();
    if (HasMouseCapture()) ApplyViewReply(Reply);
}

void SGHPlanetView::UpdateEntryDrag(FVector2D Point)
{
    const auto Pack = PackWidget.Pin();
    if (!Pack || !Pack->DragState().Pressed()) return;
    LastPoint = Point;
    const auto& Drag = Pack->DragState();
    const bool bWasPulling = Drag.Pulling();
    // 松手时也重新命中快捷栏，槽间隙不能穿透到地面。
    const bool bOverBar = Hotbar && !Pack->IsChestOpen() &&
        Hotbar->PointAt(Point, GH::Pack::FBinding{Drag.Item});
    Pack->MovePointer(Point, bOverBar);
    if (bWasPulling && !Drag.Pulling())
    {
        ClearBuildPreview();
        ClearBrush();
        if (Walker.IsValid()) Walker->Hands().PreviewCarry(false);
    }
}

FReply SGHPlanetView::CancelEntry()
{
    ResetEntryDrag();
    ClearBuildPreview();
    ClearBrush();
    return FReply::Handled().SetUserFocus(SharedThis(this)).ReleaseMouseCapture();
}

FReply SGHPlanetView::SelectUnavailable(FText Reason)
{
    if (Modes.BagOpen())
    {
        if (auto Pack = PackWidget.Pin()) Pack->Notify(Reason);
    }
    else if (BlueprintActive()) Blueprints->Report(Reason);
    else
    {
        SelectionNotice = Reason;
        SelectionNoticeUntil = FPlatformTime::Seconds() + 2.;
    }
    return FReply::Handled();
}

bool SGHPlanetView::ShowsHotbar() const
{
    return bNetworkPlayer && Camera.OnSurface() && Walker.IsValid() && !Modes.CampOpen() &&
        (!BlueprintActive() || Blueprints->Quick() || Blueprints->Browsing());
}

FReply SGHPlanetView::UseHotbar(int32 Slot)
{
    using namespace GH::Pack;
    if (!Hotbar || !ShowsHotbar() || (BlueprintActive() && Blueprints->Typing()))
        return FReply::Handled();
    if (Modes.BagOpen())
    {
        const auto Pack = PackWidget.Pin();
        if (!Pack || Pack->BlocksHotbar()) return FReply::Handled();
    }
    auto& Bar = Hotbar->Model();
    const auto Choice = Bar.Get(Slot);
    switch (Hotbar->State(Choice))
    {
    case EBindingState::Empty:
        return SelectUnavailable(GH::Building::BuildText::Label(TEXT("快捷格为空，从建造或背包面板拖入"),TEXT("Drag a choice from Build or the bag.")));
    case EBindingState::StaleDesign:
        return SelectUnavailable(GH::Building::BuildText::Label(TEXT("构件已变更，请重新绑定"),TEXT("Design changed. Bind it again.")));
    case EBindingState::Missing:
        return SelectUnavailable(GH::Building::BuildText::Label(TEXT("背包中没有此物品"),TEXT("Item unavailable in your bag.")));
    case EBindingState::Ready: break;
    }

    if (Choice.IsAssembly())
    {
        if (Modes.BagOpen())
        {
            Bar.Select(Choice, true);
            if (auto Pack = PackWidget.Pin()) Pack->Notify(Bar.Describe(Slot));
            return FReply::Handled();
        }
        // 重按当前格保留朝向和草稿。登记失败或已换版时允许重新登记。
        if (Bar.Selected() == Choice && Blueprints && Blueprints->CanReuseDesign()) return FReply::Handled();
        return UseChoice(Choice);
    }
    if (!BlueprintControlsInput() && ActiveEntry() == Choice.Item &&
        (!Choice.IsStock() || Construction.Part() == Choice.Spec))
    {
        if (Bar.PendingDesign())
        {
            Bar.CancelPending();
            if (auto Pack = PackWidget.Pin()) Pack->Notify(FText::GetEmpty());
        }
        return FReply::Handled();
    }
    return UseEntry(Choice.Item, Modes.BagOpen(), Choice.Spec);
}

FReply SGHPlanetView::UseChoice(const GH::Pack::FBinding& Choice)
{
    if (Choice.IsStock()) return UseEntry(Choice.Item, false, Choice.Spec);
    if (!Blueprints || !Blueprints->Prepare(Choice))
        return SelectUnavailable(GH::Building::BuildText::Label(TEXT("构件不可用，请检查修订或等待上一笔确认"),
            TEXT("Check the design revision or wait for the previous request")));
    return Blueprints->Equip(Choice);
}

FText SGHPlanetView::ActiveTool() const
{
    switch (Modes.Action())
    {
    case EGHBuildAction::Place:
    {
        GH::Pack::FBinding Choice;
        Choice.Item = ActiveEntry();
        Choice.Spec = Construction.Part();
        return Choice.Name();
    }
    case EGHBuildAction::Block: return GH::Building::BuildText::Label(TEXT("修复零件"),TEXT("Repair part"));
    case EGHBuildAction::Shorten: return GH::Building::BuildText::Label(TEXT("截短"),TEXT("Trim"));
    case EGHBuildAction::Dismantle: return GH::Building::BuildText::Label(TEXT("拆除"),TEXT("Dismantle"));
    case EGHBuildAction::StrikeJoint: return GH::Building::BuildText::Label(TEXT("敲击接头"),TEXT("Strike joint"));
    default: return GH::Pack::Label(ActiveEntry());
    }
}

void SGHPlanetView::AimEntry(FVector2D Point)
{
    if (!EntryDrag().Pulling() || !Walker.IsValid() || Walker->GetTraversal() != EGHTraversal::None)
    {
        ClearBuildPreview();
        ClearBrush();
        BrushHint = LOCTEXT("WaitForLanding","请等角色站稳后再试");
        return;
    }
    AimBrush(Point);
}

FReply SGHPlanetView::DropEntry(FVector2D Point)
{
    using GH::Pack::EEntry;
    if (!HasMouseCapture() || !Walker.IsValid() || !GetTickSpaceGeometry().IsUnderLocation(Point)) return CancelEntry();
    auto Pack = PackWidget.Pin();
    if (!Pack || !Pack->DragValid() || !Pack->DragState().Pressed()) return CancelEntry();
    UpdateEntryDrag(Point);
    const auto& Drag = Pack->DragState();
    if (Hotbar && Hotbar->Model().IsTarget())
    {
        if (Drag.Moved()) Pack->DropOnHotbar();
        return CancelEntry();
    }
    if (!Drag.Pulling()) return Pack->Finish(Point);
    if (!Drag.Moved()) return CancelEntry();
    AimEntry(Point);
    if (!BrushHit || !bCanBrush)
    {
        Pack->Notify(BrushHint.IsEmpty() ? LOCTEXT("Retry","请拖到可填土的位置") : BrushHint);
        return CancelEntry();
    }
    const auto* Bag = Player.IsValid() ? Player->FindComponentByClass<UGHInventoryComponent>() : nullptr;
    if (!Bag || !Bag->GetSnapshot().Layout.Has(EEntry::Fill))
    {
        Pack->Notify(INVTEXT("请先拾取填土铲"));
        return CancelEntry();
    }
    auto Reply = UseEntry(Drag.Item);
    ResetEntryDrag();
    if (Modes.BagOpen()) ClearBrush();
    return Reply;
}

#undef LOCTEXT_NAMESPACE
