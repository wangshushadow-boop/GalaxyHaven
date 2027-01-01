#include "UI/Surface/SGHPlanetView.h"
#include "Misc/ScopeExit.h"
#include "Planet/GHPlanetCharacter.h"
#include "UI/Building/SGHBlueprintPanel.h"
#include "UI/Inventory/SGHFieldPack.h"
#include "UI/Settings/SGHSettingsMenu.h"

FVector2D SGHPlanetView::AimPoint() const
{
    if (BuildAdjustment) return BuildAdjustment->Point;
    const auto& Geo = GetTickSpaceGeometry();
    if (!IsMouseLook()) return LastPoint;
    // 所有远程武器的绘制、预览和发射使用同一落点，地形工具仍走视口中心。
    const FVector2f Anchor(.5f,Combat.HasAimWeapon() ? RangedReticleY : .5f);
    return FVector2D(Geo.LocalToAbsolute(FVector2f(Geo.GetLocalSize()) * Anchor));
}

bool SGHPlanetView::HasRangedAimPoint() const
{
    return Combat.HasAimWeapon() && !Modes.BagOpen() && !Menu->Active() &&
        (IsMouseLook() || ((IsHovered() || HasMouseCapture()) && IsWorldPoint(LastPoint)));
}

FReply SGHPlanetView::FinishToolPress(bool bFreeze)
{
    // 先松左键只结束这一笔。右键仍按住时继续环视，最后松键的一方释放捕获。
    if (Camera.Controls.IsOrbiting()) return FReply::Handled();
    if (bFreeze) return MouseLook(false);
    return FReply::Handled().ReleaseMouseCapture().ReleaseMouseLock();
}

FReply SGHPlanetView::OnMouseButtonDoubleClick(const FGeometry& Geo, const FPointerEvent& Mouse)
{
    if (!Camera.Active()) return FReply::Unhandled();
    if (UsingBuildView() || (HasTerrainTool() && Walker->HeldItem() == EGHHeldItem::Drill))
        return OnMouseButtonDown(Geo, Mouse);
    if (BlueprintControlsInput()) return FReply::Handled();
    if (Combat.CanAttackWithPointer())
    {
        // 快速连射、切换瞄准或重新防御时，Slate 可能将第二次按下派发为双击。
        const auto Key = Preferences->Resolve(Mouse.GetEffectingButton(),Mouse.GetModifierKeys());
        if (Key == EKeys::LeftMouseButton ||
            (Key == EKeys::RightMouseButton && (Combat.HasAimWeapon() || Walker->HeldItem() == EGHHeldItem::Sword)))
            return OnMouseButtonDown(Geo, Mouse);
    }
    return SCompoundWidget::OnMouseButtonDoubleClick(Geo, Mouse);
}

FReply SGHPlanetView::PointerDown(const FPointerEvent& Mouse)
{
    if (Camera.Controls.IsOrbiting()) return FReply::Handled();
    const auto Button = Mouse.GetEffectingButton();
    const bool bBuildView = UsingBuildView();
    // 双击和改绑的放置键都可能绕过子控件。只在起按时拦截，已捕获的拖建可以跨过工具栏。
    if (bBuildView && !HoldingStroke() && !IsWorldPoint(Mouse.GetScreenSpacePosition())) return FReply::Handled();
    // 按住 G 点击时，先让单件或组合把手调抓点写入起点请求，再结束手势。
    const bool bPlaceWithGrip = bBuildView && Button == EKeys::LeftMouseButton && IsBuildAdjusting(EKeys::G);
    ON_SCOPE_EXIT { if (bPlaceWithGrip) EndBuildAdjustment(); };
    // 右键只暂停调整，保留原抓点、旋转轴和滚轮余量。
    if (BuildAdjustment && bBuildView && Button == EKeys::RightMouseButton) BuildAdjustment->TapUntil = 0.;
    else if (!bPlaceWithGrip) EndBuildAdjustment();
    if (bBuildView)
    {
        if (PointerInput.IsPressed()) return FReply::Handled();
        if (Button == EKeys::RightMouseButton)
        {
            Camera.Controls.Orbit();
            // 左键已有捕获。重复申请会触发 Slate 的失去捕获回调并取消拖建。
            if (HoldingStroke()) return FReply::Handled();
            LastPoint = BuildAdjustment ? BuildAdjustment->Point : FVector2D(Mouse.GetScreenSpacePosition());
            BuildFocus.PinTarget();
            return SetViewCapture(true);
        }
        if (HoldingStroke()) return FReply::Handled();
        LastPoint = Mouse.GetScreenSpacePosition();
        if (Button == EKeys::MiddleMouseButton) return SampleConstruction();
        if (Button != EKeys::LeftMouseButton) return FReply::Handled();
        PointerInput.PressPoint = LastPoint;
        DragViewFrame = MAX_uint64;
        if (BlueprintControlsInput()) return Blueprints->BeginPress(PointerInput.PressPoint) ? CapturePress() : FReply::Handled();
    }
    else if (BlueprintControlsInput()) return FReply::Handled();
    if (Modes.CampOpen()) return Button == EKeys::RightMouseButton ? ToggleCamp() : FReply::Handled();
    if (Modes.BagOpen())
    {
        if (Button != EKeys::RightMouseButton) return FReply::Handled();
        if (auto Pack = PackWidget.Pin(); Pack && Pack->DismissSplit()) return FReply::Handled();
        if (EntryDrag().Pressed()) return CancelEntry();
    }
    if (Button == EKeys::LeftMouseButton && Combat.CanAttackWithPointer())
    {
        const bool bLook = IsMouseLook();
        if (!bLook)
        {
            LastPoint = Mouse.GetScreenSpacePosition();
            if (PointerInput.IsPressed() || !IsWorldPoint(LastPoint)) return FReply::Handled();
        }
        Combat.BeginAttack();
        // 环视沿用镜头捕获。自由光标只为等待松手的射击临时捕获，单发无需捕获。
        return !bLook && Combat.IsAttackHeld() ? CapturePress() : FReply::Handled();
    }
    if (Button == EKeys::RightMouseButton)
    {
        // 钻机作业只由左键控制，右键不打断连续作业。
        if (BrushInput.Held()) return FReply::Handled();
        if (Construction.Draft().Stroke || PointerInput.IsPressed()) return FReply::Handled();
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
            Combat.SetSwordGuard(true);
        else if (Camera.CanAim() && Combat.HasAimWeapon())
            Combat.SetAim(!Combat.bAiming || !Preferences->On(GH::Options::EId::AimToggle));
        return Reply;
    }
    if (Button != EKeys::LeftMouseButton) return FReply::Unhandled();
    if (Walker.IsValid() && !Walker->Actions().Allows(EGHMotion::Tool)) return FReply::Handled();
    if (HasTerrainTool() && Walker->HeldItem() == EGHHeldItem::Drill)
    {
        const bool bLook = IsMouseLook();
        if (!bLook) PointerInput.PressPoint = LastPoint = Mouse.GetScreenSpacePosition();
        auto Reply = bLook ? FReply::Handled() : CapturePress();
        BrushInput.Press();
        AimBrush(AimPoint());
        SubmitBrush();
        return Reply;
    }
    if (Modes.UsingStrokeTool()) return BeginConstruction();
    if (IsMouseLook() || Modes.Building())
    {
        if (!IsMouseLook()) LastPoint = Mouse.GetScreenSpacePosition();
        ApplyTool(AimPoint());
        return FReply::Handled();
    }
    PointerInput.PressPoint = LastPoint = Mouse.GetScreenSpacePosition();
    // 按下时锁定已经显示的目标。快速移动再按下时，先补算最新鼠标点。
    if (!BrushInput.Target() || !BrushInput.Target()->Pointer.Equals(PointerInput.PressPoint,.25)) AimBrush(PointerInput.PressPoint);
    return CapturePress();
}

FReply SGHPlanetView::PointerUp(const FPointerEvent& Mouse)
{
    const bool bLeft = Mouse.GetEffectingButton() == EKeys::LeftMouseButton;
    const bool bRight = Mouse.GetEffectingButton() == EKeys::RightMouseButton;
    // 背包已接管这次按下，松手也交给背包，避免被场景工具提前消费。
    if (bLeft && Modes.BagOpen() && EntryDrag().Pressed()) return DropEntry(Mouse.GetScreenSpacePosition());
    if (bLeft && bBuildCapture)
    {
        if (!HoldingStroke()) return FinishToolPress(false);
        // 拖建只认移动事件，避免松键时将环视归还的光标位置算成最后一笔位移。
        if (!Camera.Controls.IsOrbiting() && BlueprintActive() && Blueprints->Selecting())
            LastPoint = Mouse.GetScreenSpacePosition();
        return Construction.Draft().Stroke ? EndConstruction() : FinishToolPress(Blueprints->EndPress());
    }
    // 临时转镜先归还光标，避免背包提前消费松键。只有发起转镜的右键可以结束捕获。
    if (Camera.Controls.IsOrbiting())
    {
        if (!bRight) return FReply::Handled();
        Camera.Controls.Reset();
        auto Reply = FReply::Handled();
        if (!HoldingStroke()) Reply.ReleaseMouseCapture().ReleaseMouseLock();
        if (!FApp::IsUnattended()) Reply.SetMousePos(LastPoint.IntPoint());
        return Reply;
    }
    if (BrushInput.Held() && bLeft)
    {
        BrushInput.Release();
        if (!PointerInput.IsPressed()) return FReply::Handled();
        PointerInput.Reset();
        return FReply::Handled().ReleaseMouseCapture();
    }
    if (BlueprintControlsInput()) return FReply::Handled();
    if (bRight && Combat.GuardActor.Control)
    {
        Combat.SetSwordGuard(false);
        return FReply::Handled();
    }
    if (Modes.CampOpen()) return FReply::Handled();
    if (Modes.BagOpen()) return FReply::Handled();
    if (bLeft && (Combat.HasAimWeapon() || Combat.IsAttackHeld()))
    {
        const bool bTemporary = PointerInput.IsPressed();
        if (bTemporary) LastPoint = Mouse.GetScreenSpacePosition();
        if (Combat.IsAttackHeld()) Combat.EndAttack(HasMouseCapture() && HasRangedAimPoint());
        // 只归还左键自己申请的捕获，松手不能释放环视或重置右键瞄准。
        return bTemporary ? FReply::Handled().ReleaseMouseCapture() : FReply::Handled();
    }
    if (bRight)
    {
        if (!Preferences->On(GH::Options::EId::AimToggle)) Combat.SetAim(false);
        return FReply::Handled();
    }
    if (!bLeft) return UsingBuildView() ? FReply::Handled() : FReply::Unhandled();
    if (IsMouseLook()) return FReply::Handled();
    if (!Modes.Building() && HasMouseCapture() &&
        PointerInput.CanClick((Mouse.GetScreenSpacePosition() - PointerInput.PressPoint).SizeSquared()))
    {
        SubmitBrush();
    }
    PointerInput.Reset();
    return FReply::Handled().ReleaseMouseCapture();
}

FReply SGHPlanetView::OnMouseMove(const FGeometry&, const FPointerEvent& Mouse)
{
    if (!Camera.Active()) return FReply::Unhandled();
    if (Menu->Active()) return FReply::Handled();
    const auto RotateFromPointer = [this, &Mouse]
    {
        const FVector2D Point = Mouse.GetScreenSpacePosition();
        RotateView(Point - LastPoint);
        LastPoint = Point;
    };
    if (!Camera.OnSurface())
    {
        // 手持物和地表工具保留到返回时使用，不参与全景拖动。
        if (!HasMouseCapture() || !PointerInput.IsPressed()) return FReply::Unhandled();
        RotateFromPointer();
        return FReply::Handled();
    }
    if (BuildAdjustment && !Camera.Controls.IsOrbiting())
    {
        auto Reply = FReply::Handled();
        const auto Origin = BuildAdjustment->Point.IntPoint();
        // G 每次都将光标归位。直接量相对归位点的位移，避免上一条事件的旧坐标造成反向跳动。
        const FVector2D Position = Mouse.GetScreenSpacePosition();
        if (Position.IntPoint() == Origin) return Reply;
        const bool bRecenter = !FApp::IsUnattended();
        const FVector2D Delta = bRecenter && BuildAdjustment->Key == EKeys::G
            ? Position-FVector2D(Origin) : FVector2D(Mouse.GetCursorDelta());
        MoveBuildAdjustment(Delta, Mouse.IsShiftDown());
        if (bRecenter) Reply.SetMousePos(Origin);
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
    // 环视只消费相对位移，哪怕鼠标已到窗口边缘。保留 LastPoint，松右键后继续拖建。
    if ((IsMouseLook() || Camera.Controls.IsOrbiting()) && Walker.IsValid())
    {
        RotateView(Mouse.GetCursorDelta());
        return FReply::Handled();
    }
    if (HoldingStroke())
    {
        // 捕获切换时的零位移悬停不能改写按下后真实拖动过的终点。
        if (FVector2D(Mouse.GetCursorDelta()).IsNearlyZero()) return FReply::Handled();
        // 组合报价可能跨帧。位移使用鼠标移动时的视图，后续环视或缩放不能改变它。
        if (DragViewFrame != GFrameCounter && (!BlueprintActive() || !Blueprints->Selecting()) &&
            LastPoint.IntPoint() != FVector2D(Mouse.GetScreenSpacePosition()).IntPoint())
        {
            DragView = Camera.Projection();
            DragViewFrame = GFrameCounter;
        }
        LastPoint = Mouse.GetScreenSpacePosition();
        return FReply::Handled();
    }
    // 放开转镜键后沿用原落点，直到玩家主动移动鼠标。Slate 会在归还捕获时合成零位移事件。
    if (BuildFocus.Pinned() && !FVector2D(Mouse.GetCursorDelta()).IsNearlyZero() &&
        LastPoint.IntPoint() != FVector2D(Mouse.GetScreenSpacePosition()).IntPoint())
    {
        // 组合预览按间隔刷新，走位时不能在下一次取点前重新固定旧射线。
        if (BlueprintControlsInput()) BuildFocus.Reset();
        else UnlockPlacement();
    }
    if (PointerInput.IsPressed() && (Modes.Building() || Combat.HasAimWeapon()))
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
    if (BrushInput.Held())
    {
        LastPoint = Mouse.GetScreenSpacePosition();
        return FReply::Handled();
    }
    PointerInput.Move((Mouse.GetScreenSpacePosition() - PointerInput.PressPoint).SizeSquared());
    if (HasTerrainTool())
    {
        // 自由光标左键移动超过容差只取消本次点击，不会同时转动相机。
        if (PointerInput.IsDragging()) LastPoint = Mouse.GetScreenSpacePosition();
        return FReply::Handled();
    }
    if (PointerInput.IsDragging() && Walker.IsValid())
    {
        RotateFromPointer();
    }
    return FReply::Handled();
}

FReply SGHPlanetView::OnMouseWheel(const FGeometry&, const FPointerEvent& Mouse)
{
    if (!Camera.Active()) return FReply::Unhandled();
    if (Menu->Active()) return FReply::Handled();
    if (!HasMouseCapture() && Blueprints && Blueprints->Browsing() && Blueprints->OverPanel(Mouse.GetScreenSpacePosition()))
        return FReply::Handled();
    if (Mouse.GetWheelDelta() == 0 || (BlueprintActive() && Blueprints->Typing())) return FReply::Handled();
    const bool bBuildView = UsingBuildView();
    if (bBuildView && !Camera.Controls.IsOrbiting() && IsBuildAdjusting(EKeys::R))
    {
        MoveBuildAdjustment(FVector2D::ZeroVector,Mouse.IsShiftDown(),Mouse.GetWheelDelta());
        return FReply::Handled();
    }
    if (EntryDrag().Pulling()) return ZoomCamera(Mouse.GetWheelDelta());
    const auto Wheel = Mouse.GetWheelDelta() > 0 ? EKeys::MouseScrollUp : EKeys::MouseScrollDown;
    if (!EntryDrag().Active() && !HoldingStroke() && Preferences->Resolve(Wheel,Mouse.GetModifierKeys()).IsValid())
    {
        // 一格滚轮等价于按下再松开。临时转镜必须按顺序应用捕获与释放。
        ApplyViewReply(Dispatch(Wheel, Mouse, true, &Mouse));
        const auto Release = Dispatch(Wheel, Mouse, false, &Mouse);
        return Release.IsEventHandled() ? Release : FReply::Handled();
    }
    if (bBuildView)
    {
        if (!HoldingStroke()) BuildFocus.PinTarget();
        return ZoomCamera(Mouse.GetWheelDelta());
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
            if ((!PointerInput.IsPressed() || BrushInput.Held()) && Mouse.GetWheelDelta() != 0)
            {
                const auto Tool = GH::Planet::TerrainTool(Walker->HeldItem()).GetValue();
                BrushInput.Adjust(Tool, Mouse.GetWheelDelta() > 0 ? 1 : -1);
                if (!IsMouseLook() && !Camera.Controls.IsOrbiting()) LastPoint = Mouse.GetScreenSpacePosition();
                AimBrush(AimPoint());
            }
            return FReply::Handled();
        }
        if (Combat.bAiming || (PointerInput.IsPressed() && HasTerrainTool())) return FReply::Handled();
    }
    return ZoomCamera(Mouse.GetWheelDelta());
}
