#include "UI/Surface/SGHPlanetView.h"
#include "UI/Building/SGHBlueprintPanel.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Planet/GHPlanetCharacter.h"

bool SGHPlanetView::UsingBuildView() const
{
    return Camera.OnSurface() && Walker.IsValid() && !Modes.PanelOpen() &&
        (Modes.Building() || (BlueprintActive() && Blueprints->Aiming()));
}

bool SGHPlanetView::PlacementRay(FVector2D Position, FVector& Eye, FVector& Aim, bool bDrag) const
{
    if (bDrag) return AimRay(Position,Eye,Aim);
    if (BuildFocus.Pinned())
    {
        const auto& Target = *BuildFocus.Target();
        Eye = Target.Eye;
        Aim = Target.Aim;
        return true;
    }
    return !IsBuildFlying() && AimRay(Position,Eye,Aim);
}

void SGHPlanetView::PinBuildCamera()
{
    if (Walker.IsValid()) Camera.StartBuild(-Walker->GetCharacterMovement()->GetGravityDirection());
    const auto& Target = BuildFocus.Target();
    if (!Target || BuildFocus.Pinned()) return;
    // 两点搭接仍用起点提交，缩放则参考当前终点。
    FGHBuildRequest End;
    const auto& Anchor = Construction.Draft().Anchor;
    const bool bEnd = Anchor && Walker->Construction().PreviewSpanPoint(Target->Eye,Target->Aim,End,
        Anchor->bFreeAlign) == GH::Building::EPlacement::Ready;
    BuildFocus.PinCamera(bEnd ? &End : nullptr);
}

void SGHPlanetView::UnlockPlacement()
{
    if (IsBuildLocked())
    {
        Construction.Alignment.ClearOffset();
        if (Blueprints) Blueprints->ClearNudge();
    }
    BuildFocus.Unlock();
}

void SGHPlanetView::ResetBuildView(bool bKeepCamera)
{
    BuildRotation.Reset();
    UnlockPlacement();
    Camera.ResetBuild(bKeepCamera);
    BuildFocus.Reset();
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
        Target->Adjust(Command,Target->AxisIndex(),Event.IsShiftDown() ? 1 : GH::Building::Module::PitchCm);
        if (BlueprintActive()) Blueprints->RefreshRotation();
        else Buildings.Outlines.Invalidate();
    }
    return true;
}

FReply SGHPlanetView::EndCameraDrag(const FPointerEvent& Mouse)
{
    const bool bPan = Camera.Controls.IsPanning();
    if (Mouse.GetEffectingButton() != (bPan ? EKeys::MiddleMouseButton : EKeys::RightMouseButton))
        return FReply::Handled();
    const auto Drag = Camera.EndBuildDrag();
    if (Drag.bDetached)
    {
        // 即使从准星模式开始飞行，松开右键后也直接用光标选点。
        auto Reply = SetViewCapture(false);
        if (!FApp::IsUnattended()) Reply.SetMousePos(LastPoint.IntPoint());
        return Reply;
    }
    FReply Reply = FReply::Handled();
    if (!Drag.bMoved)
    {
        if (bPan) Reply = SampleConstruction();
        else if (IsBuildLocked()) UnlockPlacement();
        else if (BlueprintActive()) Reply = Blueprints->Back();
        else return CancelConstruction();
    }
    if (Drag.bLook || !UsingBuildView()) return Reply;
    Camera.Controls.Reset();
    if (!FApp::IsUnattended()) Reply.SetMousePos(LastPoint.IntPoint());
    return Reply.ReleaseMouseCapture().ReleaseMouseLock();
}
