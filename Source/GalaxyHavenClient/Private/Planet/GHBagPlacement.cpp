#include "Planet/SGHPlanetView.h"
#include "Building/GHBuildText.h"
#include "Planet/GHPlanetCharacter.h"
#include "Building/SGHBlueprintPanel.h"
#include "Inventory/GHInventoryComponent.h"
#include "Inventory/GHItemCatalog.h"
#include "Inventory/SGHFieldPack.h"
#include "Inventory/SGHHotbar.h"
#include "Framework/Application/SlateApplication.h"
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
    auto Reply = CancelEntry();
    if (!HasMouseCapture()) return;
    FWidgetPath Path;
    auto& Slate = FSlateApplication::Get();
    if (Slate.GeneratePathToWidgetUnchecked(SharedThis(this),Path))
        Slate.ProcessReply(Path,Reply,nullptr,nullptr);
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
    return bNetworkPlayer && bWalking && Walker.IsValid() && !Modes.CampOpen() &&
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
        return SelectUnavailable(GH::Building::BuildText::Label(TEXT("组合已变更，请重新绑定"),TEXT("Design changed. Bind it again.")));
    case EBindingState::Missing:
        return SelectUnavailable(GH::Building::BuildText::Label(TEXT("背包中没有此物品"),TEXT("Item unavailable in your bag.")));
    case EBindingState::Ready: break;
    }

    if (Choice.IsDesign())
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
    if (!BlueprintActive() && ActiveEntry() == Choice.Item &&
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
        return SelectUnavailable(GH::Building::BuildText::Label(TEXT("组合不可用，请检查修订或等待上一笔确认"),
            TEXT("Check the design revision or wait for the previous request")));
    return Blueprints->Equip(Choice);
}

bool SGHPlanetView::CanBuild() const
{
    return Walker.IsValid() && Walker->IsLocallyControlled() && Walker->Actions().Allows(EGHMotion::Tool);
}

bool SGHPlanetView::CanUseEntry(GH::Pack::EEntry Entry) const
{
    using namespace GH::Pack;
    if (!Walker.IsValid() || !Walker->IsLocallyControlled()) return false;
    if (Entry == EEntry::Empty) return true;
    if (Entry == EEntry::Stock) return CanBuild();
    if (Entry == EEntry::Soil) Entry = EEntry::Fill;
    const auto* Bag = Player.IsValid() ? Player->FindComponentByClass<UGHInventoryComponent>() : nullptr;
    if (!Bag || !FBinding{Entry}.InBag(Bag->GetSnapshot().Layout)) return false;
    const auto Hand = HandItem(Entry);
    return Hand == EGHHeldItem::Empty ? Walker->Actions().Allows(EGHMotion::Tool) : Walker->Hands().CanEquip(Hand);
}

FReply SGHPlanetView::UseEntry(GH::Pack::EEntry Entry, bool bKeepBagOpen, TOptional<FGHPartSpec> Fixed)
{
    using namespace GH::Pack;
    const auto Blocked = [this]
    {
        auto Reply = SelectUnavailable(GH::Building::BuildText::Label(TEXT("暂时无法切换，请稍后重试"),TEXT("Cannot switch right now.")));
        if (Modes.BagOpen() && HasMouseCapture()) Reply.ReleaseMouseCapture();
        return Reply;
    };
    if (Entry == EEntry::Assembly || !CanUseEntry(Entry) ||
        (Entry == EEntry::Stock && (!Fixed || !FBinding::Stock(Fixed->Material, Fixed->Shape).Valid())))
        return Blocked();

    const bool bUseSoil = Entry == EEntry::Soil;
    if (bUseSoil) Entry = EEntry::Fill;
    const auto Hand = HandItem(Entry);
    // 手持物还会核对目录版本。只有本地换装确实生效才退出当前蓝图或工具。
    if ((Entry == EEntry::Empty || Hand != EGHHeldItem::Empty) && HeldEntry() != Entry)
    {
        Walker->Hands().EquipEntry(Entry);
        if (HeldEntry() != Entry) return Blocked();
    }
    if (bUseSoil && EntryDrag().Pulling()) SubmitBrush();
    // 拖出泥土后保留落点处的光标，点击选择则恢复开包前的镜头。
    const bool bLook = !EntryDrag().Pulling() && UsesLookCamera();
    if (Entry == EEntry::Blast) return SelectAction(EGHBuildAction::Blast,bKeepBagOpen);
    if (Entry == EEntry::Winch) return SelectAction(EGHBuildAction::Winch,bKeepBagOpen);
    if (Entry == EEntry::Stock)
    {
        const bool bChange = ActiveEntry() != Entry || Construction.Part() != *Fixed || BlueprintActive();
        if (bChange) SetBuildAction(EGHBuildAction::Place, Fixed);
        else ClearSelection();
        if (Blueprints) Blueprints->SetStock(*Fixed);
        if (bKeepBagOpen) return FReply::Handled();
        return CloseForTool(bLook);
    }

    SetBuildAction({});
    if (bKeepBagOpen || (Modes.BagOpen() && !bUseSoil))
        return FReply::Handled().ReleaseMouseCapture();
    return CloseForTool(bLook || Hand == EGHHeldItem::Sword || GH::Planet::IsRanged(Hand));
}

void SGHPlanetView::ClearSelection()
{
    if (BlueprintActive()) Blueprints->Close();
    if (Hotbar) Hotbar->Model().Select({});
    if (auto Pack = PackWidget.Pin()) Pack->Notify(FText::GetEmpty());
    if (bBowHeld || QueuedBow) CancelBowInput();
    SelectionNoticeUntil = 0.;
    bDrillHeld = false;
}

FReply SGHPlanetView::CloseForTool(bool bLook)
{
    if (Modes.BagOpen())
    {
        ResetEntryDrag();
        Modes.ClosePanel();
    }
    return MouseLook(bLook);
}

GH::Pack::EEntry SGHPlanetView::HeldEntry() const
{
    using GH::Pack::EEntry;
    if (!Walker.IsValid()) return EEntry::Empty;
    return EEntry(Walker->Hands().HeldEntry());
}

bool SGHPlanetView::IsShooting() const
{
    return !Modes.BagOpen() && !Modes.Building() && HeldEntry() == GH::Pack::EEntry::Gun;
}

GH::Pack::EEntry SGHPlanetView::ActiveEntry() const
{
    using GH::Pack::EEntry;
    if (!Modes.Building()) return HeldEntry();
    switch (Modes.Action())
    {
    case EGHBuildAction::Place: return EEntry::Stock;
    case EGHBuildAction::Shorten: return EEntry::Trim;
    case EGHBuildAction::Blast: return EEntry::Blast;
    case EGHBuildAction::Winch: return EEntry::Winch;
    default: return EEntry::Empty;
    }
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
    if (!HasMouseCapture() || !Walker.IsValid() || !GetCachedGeometry().IsUnderLocation(Point)) return CancelEntry();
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
