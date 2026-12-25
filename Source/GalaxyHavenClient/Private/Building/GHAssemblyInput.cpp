#include "Building/SGHBlueprintPanel.h"
#include "Building/GHBlueprintComponent.h"
#include "Debug/GHDebug.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Inventory/SGHHotbar.h"
#include "Planet/GHPlanetCharacter.h"
#include "Planet/SGHPlanetView.h"

namespace GH::Building
{
    bool SBlueprintPanel::Prepare(const Pack::FBinding& Choice)
    {
        auto* Component = Service();
        if (!Choice.IsDesign() || Operation || Registering || !Component || View->Placements.Pending()) return false;
        FBlueprintEntry Entry;
        if (!Library.Read(Choice.Design,Choice.Revision,Choice.Digest,Entry))
        {
            View->Hotbar->ReloadDesigns();
            View->BagNotice = INVTEXT("设计已失效，请重新绑定");
            return false;
        }
        const bool bLarge = Entry.Design.Parts.Num() > Construction::MaxPieces;
        QuickSerial = Component->Register(Entry.Design, {}, 0, bLarge);
        if (!QuickSerial) return false;
        TrackPorts(Entry.Design);
        Registering = QuickSerial;
        Deadline = FPlatformTime::Seconds() + Debug::Read(Component->GetWorld(), EGHParam::BuildReply);
        Site.Invalidate();
        bPreparing = true;
        bMirror = bRecording = false;
        Candidate.Reset();
        Turns = Lift = 0;
        Hint.Reset();
        Notice = bLarge ? TEXT("大组合分区施工，首笔确认将登记原址") : TEXT("正在核对「") + Entry.Name + TEXT("」");
        return true;
    }

    FReply SBlueprintPanel::Equip()
    {
        bPreparing = false;
        bQuick = true;
        return Switch(EMode::Place);
    }

    bool SBlueprintPanel::AimBag(FVector2D Point, bool bConfirm)
    {
        if (!bPreparing && !Prepare(View->DragDesign))
        {
            View->BrushHint = INVTEXT("设计不可用，或上一笔仍在确认");
            return false;
        }
        const auto* Scene = State();
        const auto* Component = Service();
        if (!Component || !Scene || !Scene->IsBuildingReady() || Registering ||
            Component->Completed() != QuickSerial || Component->Result() != EPlacement::Ready)
        {
            View->BrushHint = FText::FromString(Notice);
            return false;
        }
        FVector Eye, Direction;
        TGuardValue<bool> BuildingGuard(View->bBuilding,true);
        if (!View->AimRay(Point,Eye,Direction))
        {
            Candidate.Reset();
            Preview.Clear();
            View->BrushHint = INVTEXT("请拖到可见落点");
            return false;
        }
        UpdatePlacement(*Scene,Eye,Direction,bConfirm);
        View->BrushHint = FText::FromString(Hint);
        return Operation != 0;
    }

    void SBlueprintPanel::CancelBag()
    {
        if (!bPreparing) return;
        bPreparing = false;
        Candidate.Reset();
        Preview.Clear();
    }
}

FReply SGHPlanetView::UseDesign(const GH::Pack::FBinding& Choice)
{
    if (!Blueprints || !Walker.IsValid() || !Blueprints->Prepare(Choice)) return FReply::Handled();
    if (!bBagOpen) bResumeLook = IsMouseLook();
    bBagOpen = bBuilding = false;
    SelectedDesign = {};
    Hotbar->SetActiveDesign(Choice);
    Walker->Equip(EGHHeldItem::Empty);
    return Blueprints->Equip();
}

FReply SGHPlanetView::DropDesign(FVector2D Point)
{
    const auto Choice = DragDesign;
    if (!bPulling)
    {
        const bool bClick = (Point - PressPoint).SizeSquared() <= 64;
        ResetEntryDrag();
        if (bClick) return UseDesign(Choice);
        return FReply::Handled().ReleaseMouseCapture();
    }
    if (!Blueprints->AimBag(Point,true))
    {
        BagNotice = BrushHint.IsEmpty() ? INVTEXT("预览尚未确认，请重新拖放") : BrushHint;
        return CancelEntry();
    }
    ResetEntryDrag();
    SelectedDesign = {};
    bBagOpen = bBuilding = bResumeLook = false;
    LastPoint = Point;
    Walker->Equip(EGHHeldItem::Empty);
    return MouseLook(false);
}
