#include "UI/Surface/SGHPlanetView.h"
#include "Framework/Application/SlateApplication.h"
#include "Layout/WidgetPath.h"
#include "Planet/GHPlanetCharacter.h"
#include "UI/Building/SGHBlueprintPanel.h"
#include "UI/Inventory/SGHHotbar.h"
#include "UI/Settings/SGHSettingsMenu.h"

using GH::Planet::EInputLoss;

FReply SGHPlanetView::Dispatch(FKey Physical, const FInputEvent& Event, bool bDown, const FPointerEvent* Mouse)
{
    if (Menu->Active()) return FReply::Handled();
    if (Camera.Suspended()) return FReply::Unhandled();
    if (Mouse && Camera.OnSurface() && Modes.PanelOpen()) return bDown ? PointerDown(*Mouse) : PointerUp(*Mouse);
    const auto Context = Modes.Bindings(BlueprintControlsInput());
    const auto Logical = InputBindings.Resolve(*Preferences, Physical, Event.GetModifierKeys(), bDown, Event.IsRepeat(), Context);
    if (!Logical) return FReply::Handled();
    const FKey Key = Logical->Key;
    if (!Key.IsValid()) return FReply::Unhandled();
    // 全景只接收导航和转镜，地表工具与待确认草稿留到返回后再操作。
    if (!Camera.OnSurface())
    {
        if (Key == EKeys::LeftMouseButton && Camera.Active())
        {
            if (!Logical->bDown)
            {
                Camera.Controls.Reset();
                return FReply::Handled().ReleaseMouseCapture();
            }
            LastPoint = Mouse ? FVector2D(Mouse->GetScreenSpacePosition()) : AimPoint();
            return CapturePress();
        }
        if (!Logical->bDown || Event.IsRepeat()) return FReply::Handled();
        if (Key == EKeys::Home) return RestoreFollow();
        if (Key == EKeys::Escape) return OpenSettings();
        if (Key == EKeys::M) return LeaveHome();
        return FReply::Handled();
    }
    if (Key.IsMouseButton())
    {
        if (Mouse && Key == Physical) return bDown ? PointerDown(*Mouse) : PointerUp(*Mouse);
        const FVector2D Point = Mouse ? FVector2D(Mouse->GetScreenSpacePosition()) : AimPoint();
        TSet<FKey> Buttons;
        if (bDown) Buttons.Add(Key);
        const FPointerEvent MouseEvent(0, Point, Point, Buttons, Key, 0, Event.GetModifierKeys());
        return bDown ? PointerDown(MouseEvent) : PointerUp(MouseEvent);
    }
    if (!Logical->bDown) return KeyUp(Key);
    return KeyDown(FKeyEvent(Key, Event.GetModifierKeys(), Event.GetUserIndex(), bDown && Event.IsRepeat(), 0, 0));
}

FReply SGHPlanetView::OnKeyDown(const FGeometry&,const FKeyEvent& Event)
{
    // 方向键默认也是 WASD 的别名，锁定时先按物理键处理，保留 WASD 行走。
    if (!Menu->Active() && Camera.Active() && Camera.OnSurface() && NudgePlacement(Event)) return FReply::Handled();
    return Dispatch(Event.GetKey(),Event,true);
}

FReply SGHPlanetView::OnKeyUp(const FGeometry&,const FKeyEvent& Event)
{
    return Dispatch(Event.GetKey(),Event,false);
}

FReply SGHPlanetView::OnMouseButtonDown(const FGeometry&,const FPointerEvent& Mouse)
{
    return Dispatch(Mouse.GetEffectingButton(),Mouse,true,&Mouse);
}

FReply SGHPlanetView::OnMouseButtonUp(const FGeometry&,const FPointerEvent& Mouse)
{
    return Dispatch(Mouse.GetEffectingButton(),Mouse,false,&Mouse);
}

bool SGHPlanetView::IsWorldPoint(FVector2D Position) const
{
    // 子控件折叠后仍可能保留上次的几何。只有指针落在范围内时才沿 Slate 父链检查可见性。
    const auto Over = [this, Position](TSharedPtr<SWidget> Widget)
    {
        if (!Widget || !Widget->GetTickSpaceGeometry().IsUnderLocation(Position)) return false;
        while (Widget && Widget.Get() != this)
        {
            if (!Widget->GetVisibility().IsVisible()) return false;
            Widget = Widget->GetParentWidget();
        }
        return Widget.IsValid();
    };
    return GetTickSpaceGeometry().IsUnderLocation(Position) &&
        !Over(ConstructionBar.Pin()) && !Over(EditingBar.Pin()) &&
        !(Blueprints && Blueprints->Browsing() && Blueprints->OverPanel(Position)) &&
        !(Blueprints && Blueprints->OverBadge(Position)) &&
        !Over(NavigationBar.Pin()) && !Over(Hotbar) && !Over(CampButton);
}

FReply SGHPlanetView::CapturePress()
{
    Camera.Controls.Press();
    return FReply::Handled().SetUserFocus(SharedThis(this)).CaptureMouse(SharedThis(this));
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

// 自动降落、角色更换和失焦都可能发生在按键回调之外。
void SGHPlanetView::ApplyViewReply(const FReply& Reply)
{
    FWidgetPath Path;
    auto& Slate = FSlateApplication::Get();
    if (Slate.GeneratePathToWidgetUnchecked(SharedThis(this), Path))
        Slate.ProcessReply(Path, Reply, nullptr, nullptr);
}

void SGHPlanetView::ReleaseViewCapture()
{
    if (HasMouseCapture()) ApplyViewReply(FReply::Handled().ReleaseMouseCapture().ReleaseMouseLock());
}

void SGHPlanetView::OnFocusLost(const FFocusEvent& Event)
{
    InterruptInput(EInputLoss::Focus);
    ReleaseViewCapture();
    SCompoundWidget::OnFocusLost(Event);
}

void SGHPlanetView::ResetPointerInput()
{
    Camera.InterruptInput();
    BuildRotation.Reset();
    bDrillHeld = false;
    if (Blueprints) Blueprints->CancelPress();
    SetSwordGuard(false);
    SetAim(false);
    Construction.CancelStroke();
    ClearBuildPreview();
}

FReply SGHPlanetView::MouseLook(bool bEnable, bool bSwitchMode)
{
    const bool bUnlock = !bEnable && !Modes.PanelOpen() && (IsMouseLook() || Camera.Controls.IsOrbiting());
    if (bUnlock) LastPoint = AimPoint();
    if (bSwitchMode) InterruptInput(EInputLoss::SwitchMode);
    else
    {
        if (!bEnable || Modes.Building() || (bBowHeld && Camera.Controls.IsPressed()))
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

void SGHPlanetView::InterruptInput(EInputLoss Reason)
{
    // 背包丢失捕获只结束拖放或转镜，不能误取消已松手的攻击或行走。
    if (Reason == EInputLoss::BagCapture)
    {
        Camera.Controls.Reset();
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
        if (BuildFocus.Pinned() && !Camera.Controls.IsBuildDrag() && !HoldingStroke() &&
            !Camera.Controls.IsPressed() && HasKeyboardFocus()) return;
        if (!HasTerrainTool() || !HasKeyboardFocus()) ClearBrush();
        ResetPointerInput();
        return;
    }

    // 开包仍允许行走。切换模式和失焦都停止移动，切到调试窗口时保留自由机位。
    if (Reason != EInputLoss::OpenBag)
    {
        ResetBuildView(Reason == EInputLoss::Focus && UsingBuildView());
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
