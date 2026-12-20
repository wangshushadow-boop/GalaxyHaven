#include "Planet/SGHPlanetView.h"
#include "Planet/GHPlanetCharacter.h"
#include "Inventory/GHInventoryComponent.h"
#include "Inventory/GHHandSlots.h"
#include "Inventory/SGHFieldPack.h"
#include "Inventory/SGHHotbar.h"
#include "Framework/Application/SlateApplication.h"
#include "GameFramework/PlayerController.h"

#define LOCTEXT_NAMESPACE "GHBagPlacement"

// 只有固体建材映射到积木。泥土进入地形填充，工具和构件走各自的预览。
static uint8 MaterialForEntry(GH::Pack::EEntry Entry)
{
    using GH::Pack::EEntry;
    using namespace GH::Building::Block;
    switch (Entry)
    {
    case EEntry::Wood: return Wood;
    case EEntry::Stone: return Stone;
    case EEntry::Iron: return Iron;
    case EEntry::Copper: return Copper;
    default: return 0;
    }
}

FReply SGHPlanetView::PressEntry(GH::Pack::EEntry Entry, const FPointerEvent& Mouse)
{
    if (!bBagOpen || PressedEntry || Mouse.GetEffectingButton() != EKeys::LeftMouseButton)
        return FReply::Unhandled();
    BagNotice = FText::GetEmpty();
    PressedEntry = Entry;
    DragPlacement = {};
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

FReply SGHPlanetView::UseHotbar(int32 Slot)
{
    using namespace GH::Pack;
    if (!Walker.IsValid() || !bWalking || PressedEntry || bCampOpen || BlueprintActive()) return FReply::Handled();
    if (bBagOpen)
    {
        const auto Pack = PackWidget.Pin();
        if (!Pack || Pack->BlocksHotbar()) return FReply::Handled();
    }
    const EEntry Entry = Hotbar->At(Slot);
    const auto* Bag = Player.IsValid() ? Player->FindComponentByClass<UGHInventoryComponent>() : nullptr;
    // 依据最新快照复核，空格和失效的绑定不能打断现有工具或放置预览。
    if (!Bag || !FHotbar::Available(Entry,Bag->GetSnapshot().Layout)) return FReply::Handled();
    if (IsHandItem(Entry))
    {
        if (ActiveEntry() == Entry || !Walker->Hands().CanEquip(HandItem(Entry))) return FReply::Handled();
    }
    else if (ActiveEntry() == Entry ||
             !Walker->Actions().Allows(EGHMotion::Tool)) return FReply::Handled();

    if (!IsHandItem(Entry) && !PartFor(Entry)) bBuilding = true;
    return UseEntry(Entry,bBagOpen);
}

FReply SGHPlanetView::UseEntry(GH::Pack::EEntry Entry, bool bKeepBagOpen)
{
    using GH::Pack::EEntry;
    if (Entry == EEntry::Dismantle) Entry = EEntry::Tunnel;
    bDrillHeld = false;
    const bool bLook = UsesLookCamera();
    if (bBowHeld || QueuedBow) CancelBowInput();
    if (const auto Kind = GH::Pack::PartFor(Entry))
    {
        // 点选与快捷键共用构件入口。选件只切换预览，放置仍由左键确认。
        const bool bKeep = ActiveEntry() == Entry;
        bBuilding = true;
        if (!bKeep)
        {
            Part = *Kind;
            Placement = {};
            SetBuildAction(EGHBuildAction::Place);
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
    case EEntry::Cut: return Tool(EGHBuildAction::Cut);
    case EEntry::Patch: return Tool(EGHBuildAction::Patch);
    case EEntry::Grid: return Tool(EGHBuildAction::Line);
    case EEntry::Blast: return Tool(EGHBuildAction::Blast);
    case EEntry::Winch: return Tool(EGHBuildAction::Winch);
    case EEntry::Block: return Tool(EGHBuildAction::Block);
    case EEntry::Wood:
    case EEntry::Stone:
    case EEntry::Iron:
    case EEntry::Copper:
        BlockMaterial = MaterialForEntry(Entry);
        return SelectBlockTool(GH::Building::Block::ETool::Place);
    default: break;
    }
    // 直接切换手持物时保留背包。使用泥土仍需回到场景进行填充。
    const bool bUseSoil = Entry == EEntry::Soil;
    if (bUseSoil) Entry = EEntry::Fill;
    const auto Hand = GH::Pack::HandItem(Entry);
    if (!Walker.IsValid() || (Entry != EEntry::Empty && Hand == EGHHeldItem::Empty)) return CancelEntry();
    bBuilding = bShell = false;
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
    case EGHBuildAction::Place: return GH::Pack::EntryFor(Part);
    case EGHBuildAction::Cut: return EEntry::Cut;
    case EGHBuildAction::Patch: return EEntry::Patch;
    case EGHBuildAction::Blast: return EEntry::Blast;
    case EGHBuildAction::Winch: return EEntry::Winch;
    case EGHBuildAction::Block: return EEntry::Block;
    default: return IsGridTool() ? EEntry::Grid : EEntry::Empty;
    }
}

FText SGHPlanetView::ActiveTool() const
{
    switch (ActionMode)
    {
    case EGHBuildAction::Reinforce: return LOCTEXT("Reinforce","改建石墙");
    case EGHBuildAction::DoorFrame: return LOCTEXT("DoorFrame","改建门框");
    case EGHBuildAction::StrikeJoint: return LOCTEXT("PostJoint","敲击柱脚");
    default: return IsGridTool() ? GridModeName() : GH::Pack::Label(ActiveEntry());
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
    const EEntry Entry = *PressedEntry;
    // 拖动只借用原有的射线与试放规则。取消后仍是打开背包前的工具和方向。
    TGuardValue<bool> BuildingGuard(bBuilding, Entry != EEntry::Soil);
    const uint8 Material = MaterialForEntry(Entry);
    TGuardValue<EGHBuildAction> ActionGuard(ActionMode, Material ? EGHBuildAction::Block : EGHBuildAction::Place);
    TGuardValue<EPart> PartGuard(Part, GH::Pack::PartFor(Entry).Get(EPart::Foundation));
    TGuardValue<Block::ETool> BlockGuard(BlockTool, Block::ETool::Place);
    TGuardValue<uint8> MaterialGuard(BlockMaterial, Material ? Material : BlockMaterial);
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
    // 松开时重算构件和积木落点，只有与拖动预览一致才允许提交。
    const auto Shown = BuildPreview;
    AimEntry(Point);
    const bool bFill = Entry == EEntry::Soil;
    if (bFill ? (!BrushHit || !bCanBrush) : !BuildPreview)
    {
        BagNotice = BrushHint.IsEmpty() ? LOCTEXT("Retry","放置无效，请拖到可施工的位置") : BrushHint;
        return CancelEntry();
    }
    if (bFill)
    {
        const auto* Bag = Player->FindComponentByClass<UGHInventoryComponent>();
        if (!Bag || !Bag->GetSnapshot().Layout.Has(EEntry::Fill))
        {
            BagNotice = INVTEXT("请先拾取填土铲");
            return CancelEntry();
        }
        Walker->Equip(EGHHeldItem::Shovel);
        SubmitBrush();
    }
    else if (!Shown || !GH::Building::FPlacementSequence::SamePlacement(*Shown, *BuildPreview))
    {
        BagNotice = LOCTEXT("ChangedPlacement","落点已变化，请确认预览后重新拖放");
        return CancelEntry();
    }
    else if (Shown->Action == EGHBuildAction::Place)
    {
        if (!SubmitPlacement(*Shown)) return CancelEntry();
    }
    else if (!Walker->SubmitBuild(*Shown)) return CancelEntry();
    ResetEntryDrag();
    bResumeLook = false;
    LastPoint = Point;
    auto Reply = UseEntry(Entry);
    Placement = DragPlacement;
    Placement.ReleaseSnap();
    return Reply;
}

#undef LOCTEXT_NAMESPACE
