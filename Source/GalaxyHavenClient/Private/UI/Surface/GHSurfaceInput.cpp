#include "UI/Surface/SGHPlanetView.h"
#include "UI/GHUIFocus.h"
#include "UI/GHUILayout.h"
#include "Engine/LocalPlayer.h"
#include "Framework/Application/SlateUser.h"
#include "GameFramework/PlayerController.h"
#include "Layout/WidgetPath.h"
#include "Planet/GHPlanetCharacter.h"
#include "UI/Building/SGHBlueprintPanel.h"
#include "UI/Inventory/SGHHotbar.h"
#include "UI/Settings/SGHSettingsMenu.h"

using GH::Planet::EInputLoss;

FReply SGHPlanetView::Dispatch(FKey Physical, const FInputEvent& Event, bool bDown, const FPointerEvent* Mouse)
{
    if (Camera.Suspended()) return FReply::Unhandled();
    if (Menu->Active()) return FReply::Handled();
    if (Mouse && Camera.OnSurface() && Modes.PanelOpen() && GH::UI::IsPanelClick(Physical))
        return bDown ? PointerDown(*Mouse) : PointerUp(*Mouse);
    // 微调读取的是物理 Shift，优先于单键快跑和组合键延迟判定。
    if (bDown && IsBuildAdjusting(EKeys::R) && (Physical == EKeys::LeftShift || Physical == EKeys::RightShift))
    {
        BuildAdjustment->TapUntil = 0.;
        return FReply::Handled();
    }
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
                PointerInput.Reset();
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
    // 文本编辑先于改键映射，避免把文字输入转换为场景操作。
    if (!Camera.Suspended() && BlueprintActive() && Blueprints->Typing()) return Blueprints->Key(Event);
    return Dispatch(Event.GetKey(),Event,true);
}

FReply SGHPlanetView::OnKeyUp(const FGeometry&,const FKeyEvent& Event)
{
    return Dispatch(Event.GetKey(),Event,false);
}

FReply SGHPlanetView::OnPreviewMouseButtonDown(const FGeometry&, const FPointerEvent& Mouse)
{
    // 背包格和窗口会吞掉按下事件，侧键在控件处理点击之前走快捷键分派。
    const FKey Button = Mouse.GetEffectingButton();
    if (!Modes.PanelOpen() || Menu->Active() || GH::UI::IsPanelClick(Button)) return FReply::Unhandled();
    return Dispatch(Button, Mouse, true, &Mouse);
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
    const auto Over = [this, Position](const TSharedPtr<SWidget>& Widget)
    {
        return GH::UI::VisibleAt(Widget, Position, this);
    };
    return GetTickSpaceGeometry().IsUnderLocation(Position) &&
        !Over(ConstructionBar.Pin()) && !Over(EditingBar.Pin()) &&
        !(Blueprints && (Blueprints->OverPanel(Position) || Blueprints->OverBadge(Position))) &&
        !Over(NavigationBar.Pin()) && !(Hotbar && Hotbar->Contains(Position)) && !Over(CampButton);
}

FReply SGHPlanetView::CapturePress()
{
    // 拖建从起按时就接收相对位移。中途按右键不用重新捕获，也不会丢掉左键的起点。
    bBuildCapture = HoldingStroke();
    if (bBuildCapture) return SetViewCapture(true);
    PointerInput.Press();
    return FReply::Handled().SetUserFocus(SharedThis(this)).CaptureMouse(SharedThis(this));
}

FReply SGHPlanetView::SetViewCapture(bool bEnable)
{
    if (!bEnable || (UsingBuildView() && !bBuildCapture && !Camera.Controls.IsOrbiting()))
        return GH::UI::FocusPanel(AsShared());
    auto Reply = FReply::Handled().SetUserFocus(AsShared());
    // 后台自动化仅在 Slate 内捕获，避免锁定开发者的系统光标。
    if (FApp::IsUnattended()) return Reply.CaptureMouse(SharedThis(this));
    return Reply.UseHighPrecisionMouseMovement(SharedThis(this)).LockMouseToWidget(SharedThis(this));
}

void SGHPlanetView::OnMouseCaptureLost(const FCaptureLostEvent&)
{
    bBuildCapture = false;
    InterruptInput(Modes.BagOpen() ? EInputLoss::BagCapture : EInputLoss::WorldCapture);
}

// 自动降落、角色更换和失焦都可能发生在按键回调之外。
void SGHPlanetView::ApplyViewReply(const FReply& Reply)
{
    GH::UI::ApplyReply(Player.Get(), AsShared(), Reply);
}

void SGHPlanetView::ReleaseViewCapture()
{
    // 目录、背包等子控件可独立捕获。切镜不能释放其他窗口或玩家的捕获。
    const auto* Local = Player.IsValid() ? Player->GetLocalPlayer() : nullptr;
    const auto User = Local ? Local->GetSlateUser() : nullptr;
    if (!User) return;
    const bool bCapture = User->GetWeakCursorCapturePath().ContainsWidget(this);
    // 字符事件优先到达焦点子控件。切镜时结束文本输入，但不抢占外部窗口的焦点。
    const bool bChildFocus = Camera.Suspended() && User->HasFocusedDescendants(AsShared());
    if (!bCapture && !bChildFocus) return;
    auto Reply = FReply::Handled();
    if (bCapture) Reply.ReleaseMouseCapture().ReleaseMouseLock();
    if (bChildFocus) Reply.SetUserFocus(AsShared());
    ApplyViewReply(Reply);
}

void SGHPlanetView::OnFocusLost(const FFocusEvent& Event)
{
    InterruptInput(EInputLoss::Focus);
    SCompoundWidget::OnFocusLost(Event);
}

void SGHPlanetView::ResetPointerInput()
{
    PointerInput.Reset();
    Camera.InterruptInput();
    EndBuildAdjustment();
    BrushInput.Release();
    if (Blueprints) Blueprints->CancelPress();
    Combat.SetSwordGuard(false);
    Combat.SetAim(false);
    Construction.CancelStroke();
    ClearBuildPreview();
}

FReply SGHPlanetView::MouseLook(bool bEnable, bool bSwitchMode)
{
    if (UsingBuildView()) bEnable = false;
    const bool bUnlock = !bEnable && !Modes.PanelOpen() && (IsMouseLook() || Camera.Controls.IsOrbiting());
    if (bUnlock) LastPoint = AimPoint();
    if (bSwitchMode) InterruptInput(EInputLoss::SwitchMode);
    else
    {
        if (!bEnable || Modes.Building() || (Combat.IsAttackHeld() && PointerInput.IsPressed()))
        {
            if (Combat.LockedEncounter) Combat.SetTarget(nullptr);
            Combat.CancelAttacks(EInputLoss::SwitchMode);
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
        PointerInput.Reset();
        Camera.Controls.Reset();
        if (EntryDrag().Pressed()) CancelEntry();
        return;
    }
    if (Reason == EInputLoss::OpenBag)
    {
        Walk.bRollHeld = false;
        if (Walker.IsValid())
        {
            Walker->RequestRoll(false);
            Walker->Actions().ClearBuffer();
        }
        Construction.ResetIntent();
        InputBindings.ReleasePointer([this](FKey Key) { KeyUp(Key); });
    }
    else if (Combat.LockedEncounter) Combat.SetTarget(nullptr);
    Combat.CancelAttacks(Reason);

    if (Reason == EInputLoss::WorldCapture)
    {
        // 正常转镜结束保留已锁定的预览和仍按住的调整键，未命中时也可调角。
        if ((BuildFocus.Pinned() || BuildAdjustment) && !Camera.Controls.IsOrbiting() && !HoldingStroke() &&
            !PointerInput.IsPressed() && HasKeyboardFocus()) return;
        if (!HasTerrainTool() || !HasKeyboardFocus()) ClearBrush();
        ResetPointerInput();
        return;
    }

    ResetBuildView();
    // 开包仍允许行走。切换模式和失焦都停止移动。
    if (Reason != EInputLoss::OpenBag)
    {
        if (Walker.IsValid()) Walker->Actions().ClearBuffer();
        ResetEntryDrag();
        InputBindings.Reset();
        StopWalkInput();
    }
    ResetPointerInput();
    ClearBrush();
    if (Reason == EInputLoss::Focus && HasMouseCapture()) ReleaseViewCapture();
}
