#include "Planet/SGHPlanetView.h"
#include "Building/GHBuildText.h"
#include "Planet/GHPlanetCharacter.h"
#include "Building/SGHBlueprintPanel.h"
#include "Inventory/GHInventoryComponent.h"
#include "Inventory/GHHandSlots.h"
#include "Inventory/SGHFieldPack.h"
#include "Inventory/SGHHotbar.h"
#include "Framework/Application/SlateApplication.h"
#include "GameFramework/PlayerController.h"

#define LOCTEXT_NAMESPACE "GHBagPlacement"

FReply SGHPlanetView::PressEntry(GH::Pack::EEntry Entry, const FPointerEvent& Mouse)
{
    if (!bBagOpen || PressedEntry || Mouse.GetEffectingButton() != EKeys::LeftMouseButton)
        return FReply::Unhandled();
    BagNotice = FText::GetEmpty();
    PressedEntry = Entry;
    PressPoint = LastPoint = Mouse.GetScreenSpacePosition();
    // 捕获归地表视图，拖出时隐藏背包也不会丢失松开和取消事件。
    return FReply::Handled().SetUserFocus(SharedThis(this)).CaptureMouse(SharedThis(this));
}

void SGHPlanetView::ResetEntryDrag()
{
    if (auto Pack = PackWidget.Pin()) Pack->ResetDrag();
    if (Hotbar) Hotbar->ClearTarget();
    PressedEntry.Reset();
    bPulling = false;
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
    if (!PressedEntry || !Pack) return;
    LastPoint = Point;
    const bool bOutside = Pack->MovePointer(Point);
    const bool bMoved = (Point - PressPoint).SizeSquared() > 64;
    // 地表捕获指针，即使已经拖出背包，每次移动和松手也必须优先检查快捷栏。
    if (Hotbar && !Pack->IsChestOpen())
    {
        if (Hotbar->PointAt(Point,*PressedEntry))
        {
            if (bPulling)
            {
                ClearBuildPreview();
                ClearBrush();
                if (Walker.IsValid()) Walker->Hands().PreviewCarry(false);
            }
            bPulling = false;
        }
        else bPulling |= bOutside;
    }
    else bPulling |= bOutside;
    Pack->ShowDrag(Point, bMoved && !bPulling ? *PressedEntry : GH::Pack::EEntry::Empty);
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
    if (bBagOpen) BagNotice = Reason;
    else if (BlueprintActive()) Blueprints->Report(Reason);
    else
    {
        SelectionNotice = Reason;
        SelectionNoticeUntil = FPlatformTime::Seconds() + 2.;
    }
    return FReply::Handled();
}

FReply SGHPlanetView::UseHotbar(int32 Slot)
{
    using namespace GH::Pack;
    if (!Walker.IsValid() || !bWalking || PressedEntry || bCampOpen || (BlueprintActive() && !Blueprints->Quick() && !Blueprints->Browsing())) return FReply::Handled();
    if (bBagOpen)
    {
        const auto Pack = PackWidget.Pin();
        if (!Pack || Pack->BlocksHotbar()) return FReply::Handled();
    }
    const auto Choice = Hotbar->Get(Slot);
    if (Choice.IsDesign())
    {
        if (Hotbar->DesignFor(Choice.Design) != Choice)
            return SelectUnavailable(GH::Building::BuildText::Label(TEXT("组合已变更，请重新绑定"),TEXT("Design changed. Bind it again.")));
        if (bBagOpen)
        {
            SelectedDesign = Choice;
            Hotbar->SetActiveDesign(Choice);
            BagNotice = Hotbar->Describe(Slot);
            return FReply::Handled();
        }
        if (BlueprintActive()) Blueprints->Close();
        return UseDesign(Choice);
    }
    const EEntry Entry = Choice.Item;
    const auto* Bag = Player.IsValid() ? Player->FindComponentByClass<UGHInventoryComponent>() : nullptr;
    // 依据最新快照复核，空格和失效的绑定不能打断现有工具或放置预览。
    if (Entry == EEntry::Empty)
        return SelectUnavailable(GH::Building::BuildText::Label(TEXT("快捷格为空，从建造或背包面板拖入"),TEXT("Drag a choice from Build or the bag.")));
    if (!Bag || !Choice.Usable(Bag->GetSnapshot().Layout))
        return SelectUnavailable(GH::Building::BuildText::Label(TEXT("背包中没有此物品"),TEXT("Item unavailable in your bag.")));
    if (BlueprintActive()) Blueprints->Close();
    SelectedDesign = {};
    Hotbar->SetActiveDesign({});
    if (IsHandItem(Entry))
    {
        if (ActiveEntry() == Entry || !Walker->Hands().CanEquip(HandItem(Entry))) return FReply::Handled();
    }
    else if ((ActiveEntry() == Entry &&
              (ActionMode == EGHBuildAction::Place ? PartSpec : FGHPartSpec{}) == Choice.Spec) ||
             !Walker->Actions().Allows(EGHMotion::Tool)) return FReply::Handled();

    if (!IsHandItem(Entry) && !Choice.IsStock()) bBuilding = true;
    return UseEntry(Entry,bBagOpen,Choice.Spec);
}

FReply SGHPlanetView::UseEntry(GH::Pack::EEntry Entry, bool bKeepBagOpen, TOptional<FGHPartSpec> Fixed)
{
    using GH::Pack::EEntry;
    SelectionNoticeUntil = 0.;
    SelectedDesign = {};
    if (Hotbar) Hotbar->SetActiveDesign({});
    bDrillHeld = false;
    const bool bLook = UsesLookCamera();
    if (bBowHeld || QueuedBow) CancelBowInput();
    if (Entry == EEntry::Stock && Fixed && Fixed->Material)
    {
        if (Blueprints) Blueprints->SetStock(*Fixed);
        if (ActiveEntry() != Entry || PartSpec != *Fixed)
        {
            const double PreviousLength = ActionMode == EGHBuildAction::Place && Construction.LengthCm ?
                Construction.LengthCm : GH::Building::Module::StockCm(PartSpec.Shape);
            PartSpec = *Fixed;
            bBuilding = true;
            Placement = {};
            SetBuildAction(EGHBuildAction::Place);
            if (PartSpec.Shape == EGHShape::None) Construction.LengthCm = PreviousLength;
        }
        if (bKeepBagOpen) return FReply::Handled();
        bBagOpen = false;
        return MouseLook(bLook);
    }
    const auto Tool = [this,bKeepBagOpen](EGHBuildAction Action)
    {
        if (!bKeepBagOpen) return SelectAction(Action);
        SetBuildAction(Action);
        return FReply::Handled();
    };
    switch (Entry)
    {
    case EEntry::Blast: return Tool(EGHBuildAction::Blast);
    case EEntry::Winch: return Tool(EGHBuildAction::Winch);
    default: break;
    }
    // 直接切换手持物时保留背包。使用泥土仍需回到场景进行填充。
    const bool bUseSoil = Entry == EEntry::Soil;
    if (bUseSoil) Entry = EEntry::Fill;
    const auto Hand = GH::Pack::HandItem(Entry);
    if (!Walker.IsValid() || (Entry != EEntry::Empty && Hand == EGHHeldItem::Empty)) return CancelEntry();
    EndBuildMode();
    bShell = false;
    Placement = {};
    SetBuildAction(EGHBuildAction::Place);
    Walker->EquipEntry(uint8(Entry));
    if (bKeepBagOpen || (bBagOpen && !bUseSoil))
        return FReply::Handled().ReleaseMouseCapture();
    bBagOpen = false;
    // 在场景中切换武器时恢复准星。
    return MouseLook(bLook || Hand == EGHHeldItem::Sword || GH::Planet::IsRanged(Hand));
}

GH::Pack::EEntry SGHPlanetView::HeldEntry() const
{
    using GH::Pack::EEntry;
    if (!Walker.IsValid()) return EEntry::Empty;
    return EEntry(Walker->Hands().HeldEntry());
}

bool SGHPlanetView::IsShooting() const
{
    return !bBagOpen && !bBuilding && HeldEntry() == GH::Pack::EEntry::Gun;
}

GH::Pack::EEntry SGHPlanetView::ActiveEntry() const
{
    using GH::Pack::EEntry;
    if (!bBuilding) return HeldEntry();
    switch (ActionMode)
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
    switch (ActionMode)
    {
    case EGHBuildAction::Place:
    {
        GH::Pack::FBinding Choice;
        Choice.Item = ActiveEntry();
        Choice.Spec = PartSpec;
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
    using GH::Pack::EEntry;
    using namespace GH::Building;
    if (!PressedEntry || !Walker.IsValid() || Walker->GetTraversal() != EGHTraversal::None)
    {
        ClearBuildPreview();
        ClearBrush();
        BrushHint = LOCTEXT("WaitForLanding","请等角色站稳后再试");
        return;
    }
    if (*PressedEntry != EEntry::Soil) return;
    TGuardValue<bool> BuildingGuard(bBuilding,false);
    AimBrush(Point, false);
}

FReply SGHPlanetView::DropEntry(FVector2D Point)
{
    using GH::Pack::EEntry;
    const EEntry Entry = *PressedEntry;
    const double Distance = (Point - PressPoint).Size();
    if (!HasMouseCapture() || !Walker.IsValid() || !GetCachedGeometry().IsUnderLocation(Point)) return CancelEntry();
    auto Pack = PackWidget.Pin();
    if (!Pack || !Pack->DragValid()) return CancelEntry();
    UpdateEntryDrag(Point);
    if (Hotbar && Hotbar->IsTarget())
    {
        if (Distance > 8) Hotbar->Drop(Entry);
        return CancelEntry();
    }
    if (!bPulling)
    {
        if (Hotbar) Hotbar->ClearTarget();
        PressedEntry.Reset();
        return Pack->Finish(Point);
    }
    if (!GH::Pack::Draggable(Entry) || Distance <= 8) return CancelEntry();
    AimEntry(Point);
    if (!BrushHit || !bCanBrush)
    {
        BagNotice = BrushHint.IsEmpty() ? LOCTEXT("Retry","请拖到可填土的位置") : BrushHint;
        return CancelEntry();
    }
    const auto* Bag = Player->FindComponentByClass<UGHInventoryComponent>();
    if (!Bag || !Bag->GetSnapshot().Layout.Has(EEntry::Fill))
    {
        BagNotice = INVTEXT("请先拾取填土铲");
        return CancelEntry();
    }
    Walker->Equip(EGHHeldItem::Shovel);
    SubmitBrush();
    ResetEntryDrag();
    bResumeLook = false;
    LastPoint = Point;
    return UseEntry(Entry);
}

#undef LOCTEXT_NAMESPACE
