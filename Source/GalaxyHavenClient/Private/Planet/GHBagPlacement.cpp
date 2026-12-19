#include "Planet/SGHPlanetView.h"
#include "Planet/GHPlanetCharacter.h"
#include "Inventory/GHInventoryComponent.h"
#include "Inventory/GHHandSlots.h"
#include "Inventory/SGHFieldPack.h"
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

FReply SGHPlanetView::CancelEntry()
{
    if (auto Pack = PackWidget.Pin()) Pack->ResetDrag();
    PressedEntry.Reset();
    bPulling = false;
    ClearBuildPreview();
    ClearBrush();
    return FReply::Handled().SetUserFocus(SharedThis(this)).ReleaseMouseCapture();
}

FReply SGHPlanetView::UseEntry(GH::Pack::EEntry Entry)
{
    using GH::Pack::EEntry;
    if (const auto Kind = GH::Pack::PartFor(Entry)) return SelectPart(*Kind);
    switch (Entry)
    {
    case EEntry::Dismantle: return SelectAction(EGHBuildAction::Dismantle);
    case EEntry::Cut: return SelectAction(EGHBuildAction::Cut);
    case EEntry::Patch: return SelectAction(EGHBuildAction::Patch);
    case EEntry::Grid: return SelectAction(EGHBuildAction::Line);
    case EEntry::Blast: return SelectAction(EGHBuildAction::Blast);
    case EEntry::Winch: return SelectAction(EGHBuildAction::Winch);
    case EEntry::Block: return SelectAction(EGHBuildAction::Block);
    case EEntry::Wood:
    case EEntry::Stone:
    case EEntry::Iron:
    case EEntry::Copper:
        BlockMaterial = MaterialForEntry(Entry);
        return SelectBlockTool(GH::Building::Block::ETool::Place);
    case EEntry::Soil:
    case EEntry::Dig:
    case EEntry::Fill:
    case EEntry::Tunnel:
    case EEntry::Sword:
    case EEntry::Bow:
    case EEntry::Gun:
    case EEntry::Empty:
        if (!Walker.IsValid()) return CancelEntry();
        bBuilding = bBagOpen = false;
        bShell = false;
        SelectPart(Part);
        Walker->Equip(Entry == EEntry::Soil ? EGHHeldItem::Shovel : GH::Pack::HandItem(Entry));
        // 武器用准星攻击，即使从自由光标打开背包也能直接出招。
        return MouseLook(bResumeLook || Entry == EEntry::Sword || Entry == EEntry::Bow);
    default: return CancelEntry();
    }
}

GH::Pack::EEntry SGHPlanetView::HeldEntry() const
{
    using GH::Pack::EEntry;
    if (!Walker.IsValid()) return EEntry::Empty;
    return GH::Pack::HandEntry(Walker->HeldItem());
}

bool SGHPlanetView::IsShooting() const
{
    return !bBagOpen && !bBuilding && HeldEntry() == GH::Pack::EEntry::Gun;
}

FText SGHPlanetView::ActiveTool() const
{
    using GH::Pack::EEntry;
    switch (ActionMode)
    {
    case EGHBuildAction::Place: return GH::Pack::Label(GH::Pack::EntryFor(Part));
    case EGHBuildAction::Dismantle: return GH::Pack::Label(EEntry::Dismantle);
    case EGHBuildAction::Cut: return GH::Pack::Label(EEntry::Cut);
    case EGHBuildAction::Patch: return GH::Pack::Label(EEntry::Patch);
    case EGHBuildAction::Blast: return GH::Pack::Label(EEntry::Blast);
    case EGHBuildAction::Reinforce: return LOCTEXT("Reinforce","改建石墙");
    case EGHBuildAction::DoorFrame: return LOCTEXT("DoorFrame","改建门框");
    case EGHBuildAction::StrikeJoint: return LOCTEXT("PostJoint","敲击柱脚");
    case EGHBuildAction::Winch: return GH::Pack::Label(EEntry::Winch);
    case EGHBuildAction::Block: return GH::Pack::Label(EEntry::Block);
    default: return GridModeName();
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
    if (!bPulling)
    {
        auto Pack = PackWidget.Pin();
        if (!Pack) return CancelEntry();
        if (!Pack->MovePointer(Point))
        {
            PressedEntry.Reset();
            if (GH::Pack::CatalogTemplate(Entry))
                return Distance <= 8 ? UseEntry(Entry) : CancelEntry();
            return Pack->Finish(Point);
        }
        bPulling = true;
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
    else if (!Shown || !SamePlacement(*Shown, *BuildPreview))
    {
        BagNotice = LOCTEXT("ChangedPlacement","落点已变化，请确认预览后重新拖放");
        return CancelEntry();
    }
    else if (Shown->Action == EGHBuildAction::Place)
    {
        if (!SubmitPlacement(*Shown)) return CancelEntry();
    }
    else if (!Walker->SubmitBuild(*Shown)) return CancelEntry();
    PressedEntry.Reset();
    bPulling = false;
    bResumeLook = false;
    LastPoint = Point;
    auto Reply = UseEntry(Entry);
    Placement = DragPlacement;
    Placement.ReleaseSnap();
    return Reply;
}

#undef LOCTEXT_NAMESPACE
