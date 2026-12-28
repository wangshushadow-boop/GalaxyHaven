#include "UI/Surface/SGHPlanetView.h"
#include "Debug/GHDebug.h"
#include "Planet/GHPlanetCharacter.h"
#include "UI/Building/SGHBlueprintPanel.h"
#include "UI/Inventory/SGHFieldPack.h"
#include "UI/Settings/SGHSettingsMenu.h"

FVector2D SGHPlanetView::AimPoint() const
{
    if (BuildRotation) return BuildRotation->Point;
    const auto& Geo = GetTickSpaceGeometry();
    if (!IsMouseLook() || HoldingStroke()) return LastPoint;
    // 弓和枪的绘制、预览和发射共用偏上的准星，其他工具仍走视口中心。
    const bool bRanged = Walker.IsValid() && GH::Planet::IsRanged(Walker->HeldItem());
    const FVector2f Anchor(.5f,bRanged ? BowReticleY : .5f);
    return FVector2D(Geo.LocalToAbsolute(FVector2f(Geo.GetLocalSize()) * Anchor));
}

bool SGHPlanetView::HasFreeAimPoint() const
{
    return !Modes.BagOpen() && HasAimWeapon() && !Menu->Active() && !IsMouseLook() && (IsHovered() || HasMouseCapture()) &&
        IsWorldPoint(LastPoint);
}

bool SGHPlanetView::BeginToolPress(const FPointerEvent& Mouse)
{
    const bool bLook = IsMouseLook();
    PressPoint = LastPoint = bLook ? AimPoint() : FVector2D(Mouse.GetScreenSpacePosition());
    return bLook;
}

FReply SGHPlanetView::FinishToolPress(bool bLook, bool bFreeze)
{
    Camera.Controls.Reset();
    if (bFreeze) return MouseLook(false);
    return bLook ? FReply::Handled() : FReply::Handled().ReleaseMouseCapture();
}

FReply SGHPlanetView::OnMouseButtonDoubleClick(const FGeometry& Geo, const FPointerEvent& Mouse)
{
    if (!Camera.Active()) return FReply::Unhandled();
    if (UsingBuildView() || (HasTerrainTool() && Walker->HeldItem() == EGHHeldItem::Drill))
        return OnMouseButtonDown(Geo, Mouse);
    if (BlueprintControlsInput()) return FReply::Handled();
    if (CanAttackWithPointer())
    {
        // 收招前松开又迅速按住右键时，Slate 可能将第二次按下派发为双击。
        const auto Key = Preferences->Resolve(Mouse.GetEffectingButton(),Mouse.GetModifierKeys());
        if (Key == EKeys::LeftMouseButton || (Key == EKeys::RightMouseButton && Walker->HeldItem() == EGHHeldItem::Sword))
            return OnMouseButtonDown(Geo, Mouse);
    }
    return SCompoundWidget::OnMouseButtonDoubleClick(Geo, Mouse);
}

FReply SGHPlanetView::PointerDown(const FPointerEvent& Mouse)
{
    if (Camera.Controls.IsOrbiting()) return FReply::Handled();
    // 指针操作接管当前预览。之后松开旋转键不能再多转一次。
    BuildRotation.Reset();
    const auto Button = Mouse.GetEffectingButton();
    if (Button == EKeys::RightMouseButton && BlueprintActive() && Blueprints->Held()) return MouseLook(IsMouseLook());
    if (UsingBuildView() && (Button == EKeys::RightMouseButton || Button == EKeys::MiddleMouseButton))
    {
        if (Construction.Draft().Stroke && Button == EKeys::RightMouseButton) return CancelConstruction();
        if (Camera.Controls.IsPressed() || HoldingStroke()) return FReply::Handled();
        const bool bLook = IsMouseLook();
        LastPoint = bLook ? AimPoint() : FVector2D(Mouse.GetScreenSpacePosition());
        Camera.Controls.BeginDrag(Button == EKeys::MiddleMouseButton, bLook,
            GH::Debug::Read(Walker->GetWorld(), EGHParam::BuildPixels) * Preferences->Get(GH::Options::EId::Scale));
        if (IsBuildFlying())
        {
            StopWalkInput();
            PinBuildCamera();
        }
        return bLook ? FReply::Handled() : SetViewCapture(true);
    }
    if (BlueprintControlsInput())
    {
        if (Button == EKeys::RightMouseButton && !Blueprints->Browsing()) return Blueprints->Back();
        if (Button == EKeys::LeftMouseButton && Blueprints->Aiming() && !Blueprints->Held())
        {
            const bool bLook = BeginToolPress(Mouse);
            if (Blueprints->BeginPress(PressPoint,bLook) && !bLook) return CapturePress();
        }
        return FReply::Handled();
    }
    if (Modes.CampOpen()) return Button == EKeys::RightMouseButton ? ToggleCamp() : FReply::Handled();
    if (Modes.BagOpen())
    {
        if (Button != EKeys::RightMouseButton) return FReply::Handled();
        if (auto Pack = PackWidget.Pin(); Pack && Pack->DismissSplit()) return FReply::Handled();
        if (EntryDrag().Pressed()) return CancelEntry();
    }
    if (Button == EKeys::LeftMouseButton && CanAttackWithPointer()) return BeginAttack(Mouse);
    if (Button == EKeys::RightMouseButton)
    {
        // 钻机作业只由左键控制，右键不打断连续作业。
        if (bDrillHeld) return FReply::Handled();
        if (Construction.Draft().Stroke || Camera.Controls.IsPressed()) return FReply::Handled();
        const bool bPanelOpen = Modes.BagOpen() || (Blueprints && Blueprints->Browsing());
        if (!IsMouseLook() && (bPanelOpen || HasTerrainTool()))
        {
            Camera.Controls.Orbit();
            LastPoint = Mouse.GetScreenSpacePosition();
            // 浏览背包或构件时保留可见光标，普通捕获即可接收窗口外的松键。
            if (bPanelOpen) return FReply::Handled().SetUserFocus(SharedThis(this)).CaptureMouse(SharedThis(this));
            return SetViewCapture(true);
        }
        auto Reply = IsMouseLook() ? FReply::Handled() : MouseLook(true);
        if (Walker.IsValid() && Walker->HeldItem() == EGHHeldItem::Sword && !Modes.Building())
            SetSwordGuard(true);
        else if (Camera.CanAim() && HasAimWeapon())
            SetAim(!bAiming || !Preferences->On(GH::Options::EId::AimToggle));
        return Reply;
    }
    if (Button != EKeys::LeftMouseButton) return FReply::Unhandled();
    if (Walker.IsValid() && !Walker->Actions().Allows(EGHMotion::Tool)) return FReply::Handled();
    if (HasTerrainTool() && Walker->HeldItem() == EGHHeldItem::Drill)
    {
        const bool bLook = IsMouseLook();
        if (!bLook) PressPoint = LastPoint = Mouse.GetScreenSpacePosition();
        auto Reply = bLook ? FReply::Handled() : CapturePress();
        bDrillHeld = true;
        NextDrill = 0.;
        AimBrush(AimPoint());
        SubmitBrush();
        return Reply;
    }
    if (Modes.UsingStrokeTool()) return BeginConstruction(Mouse);
    if (IsMouseLook() || Modes.Building() || IsShooting())
    {
        if (!IsMouseLook()) LastPoint = Mouse.GetScreenSpacePosition();
        ApplyTool(AimPoint());
        return FReply::Handled();
    }
    PressPoint = LastPoint = Mouse.GetScreenSpacePosition();
    // 按下时锁定已经显示的目标。快速移动再按下时，先补算最新鼠标点。
    if (!BrushHit || !BrushHit->Pointer.Equals(PressPoint,.25)) AimBrush(PressPoint);
    return CapturePress();
}

FReply SGHPlanetView::PointerUp(const FPointerEvent& Mouse)
{
    if (Camera.Controls.IsBuildDrag()) return EndCameraDrag(Mouse);
    const bool bLeft = Mouse.GetEffectingButton() == EKeys::LeftMouseButton;
    const bool bRight = Mouse.GetEffectingButton() == EKeys::RightMouseButton;
    // 临时转镜先归还光标，避免背包提前消费松键。只有发起转镜的右键可以结束捕获。
    if (Camera.Controls.IsOrbiting())
    {
        if (!bRight) return FReply::Handled();
        Camera.Controls.Reset();
        auto Reply = FReply::Handled().ReleaseMouseCapture().ReleaseMouseLock();
        if (!FApp::IsUnattended()) Reply.SetMousePos(LastPoint.IntPoint());
        return Reply;
    }
    if (bDrillHeld && bLeft)
    {
        bDrillHeld = false;
        if (!Camera.Controls.IsPressed()) return FReply::Handled();
        Camera.Controls.Reset();
        return FReply::Handled().ReleaseMouseCapture();
    }
    if (BlueprintControlsInput())
    {
        if (!bLeft || !Blueprints->Held()) return FReply::Handled();
        const bool bLook = IsMouseLook();
        if (!bLook) LastPoint = Mouse.GetScreenSpacePosition();
        return FinishToolPress(bLook, Blueprints->EndPress());
    }
    if (bRight && GuardLife)
    {
        SetSwordGuard(false);
        return FReply::Handled();
    }
    if (bLeft && (bBowHeld || Melee.IsHeld())) return EndAttack(Mouse);
    if (Modes.CampOpen()) return FReply::Handled();
    if (Modes.BagOpen())
    {
        if (EntryDrag().Pressed() && bLeft) return DropEntry(Mouse.GetScreenSpacePosition());
        return FReply::Handled();
    }
    if (bRight)
    {
        if (!Preferences->On(GH::Options::EId::AimToggle)) SetAim(false);
        return FReply::Handled();
    }
    if (!bLeft) return FReply::Unhandled();
    if (Construction.Draft().Stroke) return EndConstruction(Mouse);
    if (IsMouseLook()) return FReply::Handled();
    if (!Modes.Building() && HasMouseCapture() &&
        Camera.Controls.CanClick((Mouse.GetScreenSpacePosition() - PressPoint).SizeSquared()))
    {
        SubmitBrush();
    }
    Camera.Controls.Reset();
    return FReply::Handled().ReleaseMouseCapture();
}

FReply SGHPlanetView::OnMouseMove(const FGeometry&, const FPointerEvent& Mouse)
{
    if (Menu->Active()) return FReply::Handled();
    if (!Camera.Active()) return FReply::Unhandled();
    const auto RotateFromPointer = [this, &Mouse]
    {
        const FVector2D Point = Mouse.GetScreenSpacePosition();
        RotateView(Point - LastPoint);
        LastPoint = Point;
    };
    if (!Camera.OnSurface())
    {
        // 手持物和地表工具保留到返回时使用，不参与全景拖动。
        if (!HasMouseCapture() || !Camera.Controls.IsPressed()) return FReply::Unhandled();
        RotateFromPointer();
        return FReply::Handled();
    }
    if (BuildRotation)
    {
        auto Reply = FReply::Handled();
        if (!IsMouseLook() && !FApp::IsUnattended() &&
            !BuildRotation->Point.Equals(FVector2D(Mouse.GetScreenSpacePosition()), 1.))
            Reply.SetMousePos(BuildRotation->Point.IntPoint());
        return Reply;
    }
    if (Modes.CampOpen()) return FReply::Unhandled();
    if (Modes.BagOpen() && !Camera.Controls.IsOrbiting())
    {
        if (!EntryDrag().Pressed()) return FReply::Unhandled();
        UpdateEntryDrag(Mouse.GetScreenSpacePosition());
        // 每帧只在 Tick 计算最后一次移动的预览，避免高回报率鼠标重复求解同一片积木。
        return FReply::Handled();
    }
    if (HoldingStroke())
    {
        // 捕获切换时的零位移悬停不能改写按下后真实拖动过的终点。
        if (FVector2D(Mouse.GetCursorDelta()).IsNearlyZero()) return FReply::Handled();
        // 环视模式没有系统光标，累计鼠标位移作为屏幕上的扫掠终点。
        LastPoint = IsMouseLook() ? LastPoint + FVector2D(Mouse.GetCursorDelta()) : FVector2D(Mouse.GetScreenSpacePosition());
        return FReply::Handled();
    }
    if (Camera.Controls.IsBuildDrag() && Walker.IsValid())
    {
        FVector2D Delta = Mouse.GetCursorDelta();
        if (!Camera.Controls.MoveDrag(Delta)) return FReply::Handled();
        if (Camera.Controls.IsPanning())
        {
            PinBuildCamera();
            const auto& Target = BuildFocus.Target();
            Camera.PanBuild(Delta, Target ? &Target->Point : nullptr);
        }
        else RotateView(Delta);
        return FReply::Handled();
    }
    // 放开转镜键后沿用原落点，直到玩家主动移动鼠标。Slate 会在归还捕获时合成零位移事件。
    if (BuildFocus.FollowsCamera() && !FVector2D(Mouse.GetCursorDelta()).IsNearlyZero() &&
        (IsMouseLook() || LastPoint.IntPoint() != FVector2D(Mouse.GetScreenSpacePosition()).IntPoint()))
        UnlockPlacement();
    if ((IsMouseLook() || Camera.Controls.IsOrbiting()) && Walker.IsValid())
    {
        RotateView(Mouse.GetCursorDelta());
        return FReply::Handled();
    }
    if (Camera.Controls.IsPressed() && (Modes.Building() || (Walker.IsValid() && Walker->HeldItem() == EGHHeldItem::Bow)))
    {
        LastPoint = Mouse.GetScreenSpacePosition();
        return FReply::Handled();
    }
    if (!HasMouseCapture())
    {
        // Slate 在释放捕获后会合成悬停。没有实际位移时沿用准星或临时转镜前的光标位置。
        if ((HasTerrainTool() || Modes.Building() || BlueprintControlsInput()) && FVector2D(Mouse.GetCursorDelta()).IsNearlyZero())
            return FReply::Unhandled();
        LastPoint = Mouse.GetScreenSpacePosition();
        return FReply::Unhandled();
    }
    if (bDrillHeld)
    {
        LastPoint = Mouse.GetScreenSpacePosition();
        return FReply::Handled();
    }
    Camera.Controls.Move((Mouse.GetScreenSpacePosition() - PressPoint).SizeSquared());
    if (HasTerrainTool())
    {
        // 自由光标左键移动超过容差只取消本次点击，不会同时转动相机。
        if (Camera.Controls.IsDragging()) LastPoint = Mouse.GetScreenSpacePosition();
        return FReply::Handled();
    }
    if (Camera.Controls.IsDragging() && Walker.IsValid())
    {
        RotateFromPointer();
    }
    return FReply::Handled();
}

FReply SGHPlanetView::OnMouseWheel(const FGeometry&, const FPointerEvent& Mouse)
{
    if (Menu->Active()) return FReply::Handled();
    if (!Camera.Active()) return FReply::Unhandled();
    if (!HasMouseCapture() && Blueprints && Blueprints->Browsing() && Blueprints->OverPanel(Mouse.GetScreenSpacePosition()))
        return FReply::Handled();
    if (BuildRotation)
    {
        const int32 Degrees = Mouse.IsShiftDown() ? 1 : 15;
        if (Mouse.GetWheelDelta()) RotateBuild(Mouse.GetWheelDelta() > 0 ? Degrees : -Degrees);
        return FReply::Handled();
    }
    if (UsingBuildView())
    {
        if (HoldingStroke()) return FReply::Handled();
        if (!IsBuildFlying()) PinBuildCamera();
        return ZoomCamera(Mouse.GetWheelDelta());
    }
    if (EntryDrag().Pulling()) return ZoomCamera(Mouse.GetWheelDelta());
    const auto Wheel=Mouse.GetWheelDelta()>0 ? EKeys::MouseScrollUp : EKeys::MouseScrollDown;
    if (!Modes.PanelOpen() && Preferences->Resolve(Wheel,Mouse.GetModifierKeys()).IsValid())
    {
        // 一格滚轮等价于按下再松开。临时转镜必须按顺序应用捕获与释放。
        ApplyViewReply(Dispatch(Wheel, Mouse, true, &Mouse));
        const auto Release = Dispatch(Wheel, Mouse, false, &Mouse);
        return Release.IsEventHandled() ? Release : FReply::Handled();
    }
    if (BlueprintControlsInput() || Modes.CampOpen()) return FReply::Handled();
    if (Modes.BagOpen())
    {
        if (auto Pack = PackWidget.Pin()) Pack->Wheel(Mouse.GetWheelDelta());
        return FReply::Handled();
    }
    if (Camera.OnSurface())
    {
        if (HasTerrainTool() && Mouse.IsShiftDown())
        {
            if ((!Camera.Controls.IsPressed() || bDrillHeld) && Mouse.GetWheelDelta() != 0)
            {
                const auto Tool = GH::Planet::TerrainTool(Walker->HeldItem()).GetValue();
                auto& Brush = Brushes[uint8(Tool)];
                const int32 Step = Mouse.GetWheelDelta() > 0 ? 1 : -1;
                Brush.HalfMeters = uint8(FMath::Clamp<int32>(Brush.HalfMeters+Step,FTerrainBrush::MinSteps,Brush.MaxSteps()));
                if (!IsMouseLook() && !Camera.Controls.IsOrbiting()) LastPoint = Mouse.GetScreenSpacePosition();
                AimBrush(AimPoint());
            }
            return FReply::Handled();
        }
        if (bAiming || Construction.Draft().Stroke || (Camera.Controls.IsPressed() && HasTerrainTool())) return FReply::Handled();
    }
    return ZoomCamera(Mouse.GetWheelDelta());
}
