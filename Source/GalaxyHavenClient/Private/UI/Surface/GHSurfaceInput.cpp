#include "UI/Surface/SGHPlanetView.h"
#include "UI/GHUIFocus.h"
#include "UI/GHUILayout.h"
#include "GameFramework/PlayerController.h"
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
    // 文本编辑先于改键映射，避免把文字输入转换为场景操作。
    if (BlueprintActive() && Blueprints->Typing()) return Blueprints->Key(Event);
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
    const auto Over = [this, Position](const TSharedPtr<SWidget>& Widget)
    {
        return GH::UI::VisibleAt(Widget, Position, this);
    };
    return GetTickSpaceGeometry().IsUnderLocation(Position) &&
        !Over(ConstructionBar.Pin()) && !Over(EditingBar.Pin()) &&
        !(Blueprints && Blueprints->Browsing() && Blueprints->OverPanel(Position)) &&
        !(Blueprints && Blueprints->OverBadge(Position)) &&
        !Over(NavigationBar.Pin()) && !Over(Hotbar) && !Over(CampButton);
}

FReply SGHPlanetView::CapturePress()
{
    // 拖建只需要 Slate 接收窗口外的松键，不占用相机的按键状态。
    bBuildCapture = HoldingStroke();
    if (!bBuildCapture) Camera.Controls.Press();
    return FReply::Handled().SetUserFocus(SharedThis(this)).CaptureMouse(SharedThis(this));
}

FReply SGHPlanetView::SetViewCapture(bool bEnable)
{
    // 从快捷栏、目录或背包进入施工都释放光标，只有按住右键时临时接管。
    if (!bEnable || (UsingBuildView() && !Camera.Controls.IsOrbiting())) return GH::UI::FocusPanel(AsShared());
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
    if (HasMouseCapture()) ApplyViewReply(FReply::Handled().ReleaseMouseCapture().ReleaseMouseLock());
}

void SGHPlanetView::OnFocusLost(const FFocusEvent& Event)
{
    InterruptInput(EInputLoss::Focus);
    SCompoundWidget::OnFocusLost(Event);
}

void SGHPlanetView::ResetPointerInput()
{
    Camera.InterruptInput();
    BuildAdjustment.Reset();
    bDrillHeld = false;
    if (Blueprints) Blueprints->CancelPress();
    SetSwordGuard(false);
    SetAim(false);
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
        if (BuildFocus.Pinned() && !Camera.Controls.IsOrbiting() && !HoldingStroke() &&
            !Camera.Controls.IsPressed() && HasKeyboardFocus()) return;
        if (!HasTerrainTool() || !HasKeyboardFocus()) ClearBrush();
        ResetPointerInput();
        return;
    }

    // 开包仍允许行走。切换模式和失焦都停止移动。
    if (Reason != EInputLoss::OpenBag)
    {
        ResetBuildView();
        LastBuildPoint.Reset();
        if (Walker.IsValid()) Walker->Actions().ClearBuffer();
        ResetEntryDrag();
        InputBindings.Reset();
        StopWalkInput();
    }
    ResetPointerInput();
    ClearBrush();
    if (Reason == EInputLoss::Focus) ReleaseViewCapture();
}
