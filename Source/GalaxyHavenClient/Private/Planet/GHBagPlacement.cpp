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
    DragPlacement = {};
    DragSpec = Hotbar ? Hotbar->Selection(Entry).Spec : FGHPartSpec{};
    PressPoint = LastPoint = Mouse.GetScreenSpacePosition();
    // 捕获归地表视图，拖出时隐藏背包也不会丢失松开和取消事件。
    return FReply::Handled().SetUserFocus(SharedThis(this)).CaptureMouse(SharedThis(this));
}

void SGHPlanetView::ResetEntryDrag()
{
    if (auto Pack = PackWidget.Pin()) Pack->ResetDrag();
    if (Hotbar) Hotbar->ClearTarget();
    if (DragDesign.IsDesign() && Blueprints) Blueprints->CancelBag();
    DragDesign = {};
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
        if (Hotbar->PointAt(Point,*PressedEntry,DragDesign.IsDesign()))
        {
            if (bPulling)
            {
                if (DragDesign.IsDesign()) Blueprints->CancelBag();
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
    if (!Walker.IsValid() || !bWalking || PressedEntry || bCampOpen || (BlueprintActive() && !Blueprints->Quick())) return FReply::Handled();
    if (bBagOpen)
    {
        const auto Pack = PackWidget.Pin();
        if (!Pack || Pack->BlocksHotbar()) return FReply::Handled();
    }
    const auto Choice = Hotbar->Get(Slot);
    if (Choice.IsDesign())
    {
        if (!Hotbar->Designs().Contains(Choice)) return FReply::Handled();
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
    if (!Bag || !Choice.Usable(Bag->GetSnapshot().Layout)) return FReply::Handled();
    if (BlueprintActive()) Blueprints->Close();
    SelectedDesign = {};
    Hotbar->SetActiveDesign({});
    if (IsHandItem(Entry))
    {
        if (ActiveEntry() == Entry || !Walker->Hands().CanEquip(HandItem(Entry))) return FReply::Handled();
    }
    else if ((ActiveEntry() == Entry && !Construction.HasRecipe() &&
              (ActionMode == EGHBuildAction::Place ? PartSpec : FGHPartSpec{}) == Choice.Spec) ||
             !Walker->Actions().Allows(EGHMotion::Tool)) return FReply::Handled();

    if (!IsHandItem(Entry) && !PartFor(Entry)) bBuilding = true;
    return UseEntry(Entry,bBagOpen,Choice.Spec);
}

FReply SGHPlanetView::UseEntry(GH::Pack::EEntry Entry, bool bKeepBagOpen, TOptional<FGHPartSpec> Fixed)
{
    using GH::Pack::EEntry;
    SelectedDesign = {};
    if (Hotbar) Hotbar->SetActiveDesign({});
    if (Entry == EEntry::Dismantle) Entry = EEntry::Tunnel;
    bDrillHeld = false;
    const bool bLook = UsesLookCamera();
    if (bBowHeld || QueuedBow) CancelBowInput();
    const FGHPartSpec Selected = Fixed ? *Fixed : Hotbar ? Hotbar->Selection(Entry).Spec : FGHPartSpec{};
    auto Kind = GH::Pack::PartFor(Entry);
    if (Selected.Shape != EGHShape::None) Kind = GH::Building::EPart::Module;
    if (Kind)
    {
        // 点选与快捷键共用构件入口。选件只切换预览，放置仍由左键确认。
        const bool bKeep = ActiveEntry() == Entry && !Construction.HasRecipe() && PartSpec == Selected && Part == *Kind;
        bBuilding = true;
        if (!bKeep)
        {
            Part = *Kind;
            PartSpec = Selected;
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
    if (const uint8 Material = GH::Pack::MaterialForEntry(Entry))
    {
        BlockMaterial = Material;
        BlockTool = GH::Building::Block::ETool::Place;
        auto Reply = Tool(EGHBuildAction::Block);
        bPinnedBlockMaterial = true;
        return Reply;
    }
    switch (Entry)
    {
    case EEntry::Cut: return Tool(EGHBuildAction::Cut);
    case EEntry::Patch: return Tool(EGHBuildAction::Patch);
    case EEntry::Grid: return Tool(EGHBuildAction::Line);
    case EEntry::Blast: return Tool(EGHBuildAction::Blast);
    case EEntry::Winch: return Tool(EGHBuildAction::Winch);
    case EEntry::Block: return Tool(EGHBuildAction::Block);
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
    case EGHBuildAction::Place: return Part == GH::Building::EPart::Module ?
        GH::Pack::EntryForModule(PartSpec.Material) : GH::Pack::EntryFor(Part);
    case EGHBuildAction::Cut: return EEntry::Cut;
    case EGHBuildAction::Patch: return EEntry::Patch;
    case EGHBuildAction::Blast: return EEntry::Blast;
    case EGHBuildAction::Winch: return EEntry::Winch;
    case EGHBuildAction::Block: return bPinnedBlockMaterial ? GH::Pack::EntryForBlock(BlockMaterial) : EEntry::Block;
    default: return IsGridTool() ? EEntry::Grid : EEntry::Empty;
    }
}

FText SGHPlanetView::ActiveTool() const
{
    switch (ActionMode)
    {
    case EGHBuildAction::Place:
        if (Part == GH::Building::EPart::Module)
        {
            GH::Pack::FBinding Choice;
            Choice.Item = ActiveEntry();
            Choice.Spec = PartSpec;
            return Choice.Name();
        }
        return GH::Pack::Label(ActiveEntry());
    case EGHBuildAction::MaterialSwap: return GH::Building::BuildText::Label(TEXT("原位换料"),TEXT("Replace material"));
    case EGHBuildAction::Reinforce: return LOCTEXT("Reinforce","改建石墙");
    case EGHBuildAction::DoorFrame: return LOCTEXT("DoorFrame","改建门框");
    case EGHBuildAction::StrikeJoint: return GH::Building::BuildText::Label(TEXT("敲击接头"),TEXT("Strike joint"));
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
    if (DragDesign.IsDesign())
    {
        Blueprints->AimBag(Point,false);
        return;
    }
    const EEntry Entry = *PressedEntry;
    // 拖动只借用原有的射线与试放规则。取消后仍是打开背包前的工具和方向。
    TGuardValue<bool> BuildingGuard(bBuilding, Entry != EEntry::Soil);
    const bool bModule = DragSpec.Shape != EGHShape::None;
    TGuardValue<FGHPartSpec> ShapeGuard(PartSpec,DragSpec);
    const uint8 Material = bModule ? 0 : GH::Pack::MaterialForEntry(Entry);
    TGuardValue<EGHBuildAction> ActionGuard(ActionMode, Material ? EGHBuildAction::Block : EGHBuildAction::Place);
    TGuardValue<EGHBuildRecipe> RecipeGuard(Construction.Mode, EGHBuildRecipe::Single);
    TGuardValue<EPart> PartGuard(Part, bModule ? EPart::Module : GH::Pack::PartFor(Entry).Get(EPart::Foundation));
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
        if (Distance > 8)
        {
            if (!DragDesign.IsDesign())
            {
                // 拖入场景调整过轴向再拖回快捷栏时，绑定最后预览的实际杆件。
                if (Hotbar->CanDropHere() && DragSpec.Shape != EGHShape::None) Hotbar->Choose(Entry,DragSpec);
                Hotbar->Drop(Entry);
            }
            else if (!Hotbar->BindDesign(DragDesign)) BagNotice = INVTEXT("请拖入有效快捷格");
        }
        return CancelEntry();
    }
    if (DragDesign.IsDesign()) return DropDesign(Point);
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
    auto Reply = UseEntry(Entry,false,DragSpec);
    Placement = DragPlacement;
    Placement.ReleaseSnap();
    return Reply;
}

#undef LOCTEXT_NAMESPACE
