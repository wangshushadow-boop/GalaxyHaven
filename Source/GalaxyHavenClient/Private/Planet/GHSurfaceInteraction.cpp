#include "Planet/GHSurfaceInteraction.h"
#include "Planet/SGHPlanetView.h"
#include "Building/SGHBlueprintPanel.h"
#include "Framework/Application/SlateApplication.h"
#include "GameFramework/PlayerController.h"
#include "Inventory/SGHFieldPack.h"
#include "Inventory/SGHHotbar.h"
#include "Journey/GHJourney.h"
#include "Layout/WidgetPath.h"
#include "Planet/GHPlanetCharacter.h"

using GH::Planet::EInputLoss;
using GH::Planet::FSurfaceInteraction;

void SGHPlanetView::SyncBuildSession() const
{
    // 只浏览材料或构件时不申请施工范围。
    if (Walker.IsValid())
        Walker->Construction().SetBuildMode(bWalking && (Modes.Building() || (Blueprints && Blueprints->Placing())));
}

bool SGHPlanetView::BlueprintActive() const
{
    return Blueprints && Blueprints->Active();
}

bool SGHPlanetView::BlueprintControlsInput() const
{
    // 浏览目录时只有面板内的控件处理输入，场景仍沿用原有操作。
    return BlueprintActive() && (!Blueprints->Browsing() || Blueprints->Typing());
}

bool SGHPlanetView::HoldingStroke() const
{
    return Construction.Draft().Stroke || (BlueprintActive() && Blueprints->Held());
}

FReply SGHPlanetView::ToggleBag(GH::Pack::EPage Page)
{
    if (BlueprintControlsInput() || Modes.CampOpen()) return FReply::Handled();
    if (BlueprintActive()) Blueprints->Close();
    if (!Modes.BagOpen())
    {
        const bool bLook = IsMouseLook();
        InterruptInput(EInputLoss::OpenBag);
        Modes.OpenPanel(FSurfaceInteraction::EPanel::Bag,bLook);
        if (auto Pack = PackWidget.Pin()) Pack->Open(Page);
        return SetViewCapture(false);
    }

    // 右键仍按住时也可以关包，恢复镜头前先结束临时转镜。
    PointerState.Reset();
    ResetEntryDrag();
    if (!Hotbar || !Hotbar->Model().PendingDesign()) return SetViewCapture(Modes.ClosePanel());
    // 只有普通关包才应用待选组合，登记失败时留在背包显示原因。
    const auto Choice = Hotbar->Model().Selected();
    Hotbar->Model().CancelPending();
    return UseChoice(Choice);
}

FReply SGHPlanetView::ToggleCamp()
{
    if (BlueprintControlsInput() || !bWalking || !bNetworkPlayer || Modes.BagOpen() || !Player.IsValid()) return FReply::Handled();
    if (Modes.CampOpen()) return MouseLook(Modes.ClosePanel());
    auto* Journey = Player->FindComponentByClass<UGHJourney>();
    if (!Journey) return FReply::Handled();
    if (BlueprintActive()) Blueprints->Close();
    if (!IsValid(Journey->State().Camp)) Journey->Send(EGHAction::Open);
    Modes.OpenPanel(FSurfaceInteraction::EPanel::Camp,IsMouseLook());
    Construction.ResetIntent();
    return MouseLook(false,true);
}

void SGHPlanetView::PrepareDesignInput()
{
    Modes.RememberLook(IsMouseLook());
    if (Hotbar) Hotbar->Model().CancelPending();
    Construction.ResetIntent(Modes.Placing());
}

FReply SGHPlanetView::SwitchBlueprintMode(bool bRestoreLook)
{
    if (bRestoreLook && BlueprintActive() && Blueprints->Quick()) PrepareDesignInput();
    if (Blueprints && Blueprints->Placing() && Walker.IsValid())
        Walker->Hands().EquipEntry(GH::Pack::EEntry::Empty);
    if (Modes.BagOpen()) ResetEntryDrag();
    // 仅开关目录时切换光标即可，保留正在按住的移动键及其松键映射。
    const bool bSwitchTool = Modes.Building() || BlueprintControlsInput();
    const bool bLook = Modes.SwitchBlueprint(bRestoreLook);
    SyncBuildSession();
    if (bSwitchTool)
    {
        BlockGun = {};
        return MouseLook(bLook,true);
    }
    ResetBuildView();
    if (!bLook && !HasMouseCapture()) return SetViewCapture(false);
    return MouseLook(bLook);
}

FReply SGHPlanetView::OpenBlueprints()
{
    if (!bNetworkPlayer || (!Modes.BagOpen() && !Modes.Building()) || !Walker.IsValid() || !Blueprints ||
        EntryDrag().Active() || Construction.Draft().Stroke || Placements.Pending()) return FReply::Handled();
    PrepareDesignInput();
    return Blueprints->Open(true);
}

FReply SGHPlanetView::ToggleConstruction()
{
    if (!bNetworkPlayer || !bWalking || !Walker.IsValid() || !Blueprints || EntryDrag().Active()) return FReply::Handled();
    if (BlueprintActive()) return Blueprints->Quick() ? Blueprints->Open() : Blueprints->Exit();

    PrepareDesignInput();
    Construction.Alignment.SelectAxis(GH::Building::FBuildAlignment::StockAxis);
    return Blueprints->Open();
}

FReply SGHPlanetView::CancelConstruction()
{
    const bool bContinue = Construction.Draft().Active();
    ResetBuildView(bContinue);
    Construction.ResetIntent();
    LastBuildPoint.Reset();
    if (!bContinue)
    {
        Modes.SetTool({});
        SyncBuildSession();
    }
    return MouseLook(false);
}

void SGHPlanetView::ResetPointerInput()
{
    CameraDrag.Reset();
    BuildRotation.Reset();
    bDrillHeld = false;
    if (Blueprints) Blueprints->CancelPress();
    SetSwordGuard(false);
    PointerState.Reset();
    SetAim(false);
    Construction.CancelStroke();
    ClearBuildPreview();
}

FReply SGHPlanetView::MouseLook(bool bEnable, bool bSwitchMode)
{
    const bool bUnlock = !bEnable && !Modes.PanelOpen() && (IsMouseLook() || PointerState.IsOrbiting());
    if (bUnlock) LastPoint = AimPoint();
    if (bSwitchMode) InterruptInput(EInputLoss::SwitchMode);
    else
    {
        if (!bEnable || Modes.Building() || (bBowHeld && PointerState.IsPressed()))
        {
            if (LockedEncounter) SetCombatTarget(nullptr);
            CancelAttacks(EInputLoss::SwitchMode);
        }
        ResetPointerInput();
    }
    auto Reply = SetViewCapture(bEnable);
    if (bUnlock && !FApp::IsUnattended()) Reply.SetMousePos(LastPoint.IntPoint());
    return Reply;
}

FReply SGHPlanetView::SetViewCapture(bool bEnable)
{
    auto Reply = FReply::Handled().SetUserFocus(SharedThis(this));
    if (!bEnable) return Reply.ReleaseMouseCapture().ReleaseMouseLock();
    // 后台自动化仅在 Slate 内捕获，避免锁定开发者的系统光标。
    if (FApp::IsUnattended()) return Reply.CaptureMouse(SharedThis(this));
    return Reply.UseHighPrecisionMouseMovement(SharedThis(this)).LockMouseToWidget(SharedThis(this));
}

void SGHPlanetView::OnMouseCaptureLost(const FCaptureLostEvent&)
{
    InterruptInput(Modes.BagOpen() ? EInputLoss::BagCapture : EInputLoss::WorldCapture);
}

void SGHPlanetView::InterruptInput(EInputLoss Reason)
{
    // 背包丢失捕获只结束拖放或转镜，不能误取消已松手的攻击或行走。
    if (Reason == EInputLoss::BagCapture)
    {
        PointerState.Reset();
        if (EntryDrag().Pressed()) CancelEntry();
        return;
    }
    if (Reason == EInputLoss::OpenBag)
    {
        ResetBuildView();
        Construction.ResetIntent();
        InputBindings.ReleasePointer([this](FKey Key) { KeyUp(Key); });
    }
    else if (LockedEncounter) SetCombatTarget(nullptr);
    CancelAttacks(Reason);

    if (Reason == EInputLoss::WorldCapture)
    {
        // 正常转镜结束不应抹掉已锁定的预览。
        if (BuildFocus.Pinned() && !CameraDrag && !HoldingStroke() &&
            !PointerState.IsPressed() && HasKeyboardFocus()) return;
        if (!HasTerrainTool() || !HasKeyboardFocus()) ClearBrush();
        ResetPointerInput();
        return;
    }

    // 开包仍允许行走。切换模式和失焦都停止移动，切到调试窗口时保留自由机位。
    if (Reason != EInputLoss::OpenBag)
    {
        ResetBuildView(Reason == EInputLoss::Focus && UsingBuildView());
        BuildCamera.PendingMove = BuildCamera.ZoomTravel = FVector::ZeroVector;
        Construction.Alignment.HoldFree(false);
        if (Blueprints) Blueprints->HoldFree(false);
        LastBuildPoint.Reset();
        if (Walker.IsValid()) Walker->Actions().ClearBuffer();
        ResetEntryDrag();
        InputBindings.Reset();
        StopWalkInput();
    }
    ResetPointerInput();
    ClearBrush();
}

void SGHPlanetView::StopWalkInput()
{
    HeldKeys.Reset();
    bRunLocked=bSprintLocked=false;
    LastForward=-1.;
    if (Walker.IsValid())
    {
        Walker->StopJumping();
        Walker->RequestRoll(false);
        Walker->SetSprinting(false);
    }
}

void SGHPlanetView::OnFocusLost(const FFocusEvent& Event)
{
    InterruptInput(EInputLoss::Focus);
    if (HasMouseCapture())
    {
        FWidgetPath Path;
        auto& Slate = FSlateApplication::Get();
        if (Slate.GeneratePathToWidgetUnchecked(SharedThis(this), Path))
            Slate.ProcessReply(Path, FReply::Handled().ReleaseMouseCapture().ReleaseMouseLock(), nullptr, nullptr);
    }
    SCompoundWidget::OnFocusLost(Event);
}
