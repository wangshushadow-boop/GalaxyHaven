#include "Planet/SGHPlanetView.h"
#include "Building/SGHBlueprintPanel.h"
#include "Planet/GHPlanetCharacter.h"

bool SGHPlanetView::UsingBuildView() const
{
    return bWalking && Walker.IsValid() && !bCampOpen && !bBagOpen &&
        (bBuilding || (BlueprintActive() && Blueprints->Aiming()));
}

bool SGHPlanetView::PlacementRay(FVector2D Position, FVector& Eye, FVector& Aim) const
{
    if (BuildPin != EBuildPin::None && Construction.Focus)
    {
        Eye = Construction.Focus->Eye;
        Aim = Construction.Focus->Aim;
        return true;
    }
    return !IsBuildFlying() && AimRay(Position,Eye,Aim);
}

void SGHPlanetView::PinBuildCamera()
{
    StartBuildCamera();
    if (!Construction.Focus) return;
    // 两点搭接仍用起点提交，遮挡透明和缩放则参考当前终点。
    if (BuildPin == EBuildPin::None && Construction.Anchor)
    {
        auto& Focus = *Construction.Focus;
        FGHBuildRequest End;
        if (Walker->PreviewSpanPoint(Focus.Eye,Focus.Aim,End,Construction.Anchor->bFreeAlign) == GH::Building::EPlacement::Ready)
        {
            Focus.Point = End.Hit;
            Focus.TargetId = End.TargetId;
        }
    }
    if (!IsBuildLocked()) BuildPin = EBuildPin::Camera;
}

void SGHPlanetView::UpdateBuildFocus(const FGHBuildRequest& Request, GH::Building::EPlacement& Result)
{
    using namespace GH::Building;
    auto& Focus = Construction.Focus;
    if (BuildPin == EBuildPin::None)
    {
        if (Request.Aim.IsNormalized())
            Focus = FConstructionTool::FFocus{Request.Eye,Request.Aim,Request.Hit,Request.TargetId};
        else Focus.Reset();
        return;
    }
    // 锁定后若其他玩家拆掉宿主或改动地形，不能沿旧射线把材料装到后面的物体上。
    if (Result == EPlacement::Ready && (!Focus || Focus->TargetId != Request.TargetId ||
        (!Request.TargetId && !Focus->Point.Equals(Request.Hit,1.))))
        Result = EPlacement::Stale;
}

void SGHPlanetView::UnlockPlacement()
{
    if (IsBuildLocked())
    {
        Placement.FaceOffset = FIntPoint::ZeroValue;
        if (Blueprints) Blueprints->ClearNudge();
    }
    BuildPin = EBuildPin::None;
}

void SGHPlanetView::ResetBuildView(bool bKeepCamera)
{
    UnlockPlacement();
    if (!bKeepCamera || !BuildCamera.bDetached) BuildCamera.Reset();
    Construction.Focus.Reset();
    Construction.Section.Restore();
}

bool SGHPlanetView::NudgePlacement(const FKeyEvent& Event)
{
    if (!IsBuildLocked() || IsBuildFlying()) return false;
    using GH::Building::EAlignmentCommand;
    const auto Key = Event.GetKey();
    EAlignmentCommand Command;
    if (Key == EKeys::Left) Command = EAlignmentCommand::Left;
    else if (Key == EKeys::Right) Command = EAlignmentCommand::Right;
    else if (Key == EKeys::Up) Command = EAlignmentCommand::Up;
    else if (Key == EKeys::Down) Command = EAlignmentCommand::Down;
    else return false;
    if (auto* Target = RotationTarget())
    {
        Target->Adjust(Command,Target->Axis,Event.IsShiftDown() ? 1 : GH::Building::Module::PitchCm);
        if (BlueprintActive()) Blueprints->RefreshRotation();
        else Construction.Outlines.Invalidate();
    }
    return true;
}

FReply SGHPlanetView::EndCameraDrag(const FPointerEvent& Mouse)
{
    if (Mouse.GetEffectingButton() != CameraDrag->Button) return FReply::Handled();
    const auto Drag = *CameraDrag;
    const bool bFlight = IsBuildFlying() && (Drag.bMoved || FPlatformTime::Seconds() - Drag.PressedAt >= .25);
    CameraDrag.Reset();
    if (bFlight)
    {
        BuildCamera.bDetached = true;
        PointerState.Reset();
        // 即使从准星模式开始飞行，松开右键后也直接用光标选点。
        auto Reply = SetViewCapture(false);
        if (!FApp::IsUnattended()) Reply.SetMousePos(LastPoint.IntPoint());
        return Reply;
    }
    // 自由光标还持有 Slate 捕获，取样时保留 Orbit 状态才能使用原光标而非屏幕准星。
    if (Drag.bLook) PointerState.Reset();
    FReply Reply = FReply::Handled();
    if (!Drag.bMoved)
    {
        if (Drag.Button == EKeys::MiddleMouseButton) Reply = SampleConstruction();
        else if (IsBuildLocked()) UnlockPlacement();
        else if (BlueprintActive()) Reply = Blueprints->Press(Mouse);
        else return CancelConstruction();
    }
    if (Drag.bLook || !UsingBuildView()) return Reply;
    PointerState.Reset();
    if (!FApp::IsUnattended()) Reply.SetMousePos(LastPoint.IntPoint());
    return Reply.ReleaseMouseCapture().ReleaseMouseLock();
}
