#include "UI/Surface/SGHPlanetView.h"
#include "UI/Building/GHBuildText.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Building/GHConstructionTarget.h"
#include "Camera/GHCameraProjection.h"
#include "HAL/IConsoleManager.h"
#include "Settings/GHRuleDefaults.h"
#include "Building/GHWinch.h"
#include "Building/GHPartShape.h"
#include "UI/Building/SGHBlueprintPanel.h"
#include "Debug/GHDebug.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Planet/GHPlanetCharacter.h"

namespace
{
    void BindBuildInput(UGHDebugTuning& Store, EGHParam Id, TAutoConsoleVariable<float>& Variable)
    {
        // 控制台只提供显式的本机覆盖。保留声明的 double 精度，避免把 0.28f 误判成用户修改。
        const auto Refresh = [&Store, Id](IConsoleVariable* CVar)
        {
            const auto& Def = GH::Debug::Def(Id);
            const double Initial = Def.Setting.GetValue();
            const float Value = CVar->GetFloat();
            const bool bExplicit = (CVar->GetFlags() & ECVF_SetByMask) != ECVF_SetByConstructor;
            if (!bExplicit || !FMath::IsFinite(Value))
            {
                Store.SetBaseline(Id, Store.Configured(Id, Initial));
                return;
            }
            Store.SetBaseline(Id, Value == float(Initial) ? Initial : FMath::Clamp(double(Value), Def.Min, Def.Max));
        };
        auto& Changed = Variable->OnChangedDelegate();
        if (!Changed.IsBoundToObject(&Store)) Changed.AddWeakLambda(&Store, Refresh);
        Refresh(Variable.AsVariable());
    }

    TAutoConsoleVariable<float> BuildReplySeconds(TEXT("gh.Build.ReplySeconds"), float(GH::Defaults::BuildReply),
        TEXT("施工回执等待上限（秒）"));
    TAutoConsoleVariable<float> BuildMovePixels(TEXT("gh.Build.MovePixels"), float(GH::Defaults::BuildPixels),
        TEXT("拖动选区阈值（像素）"));
}

void SGHPlanetView::ConfigureBuildTools(UWorld& World)
{
    if (auto* Store = World.GetSubsystem<UGHDebugTuning>())
    {
        BindBuildInput(*Store, EGHParam::BuildReply, BuildReplySeconds);
        BindBuildInput(*Store, EGHParam::BuildPixels, BuildMovePixels);
    }
}

void SGHPlanetView::SetBuildAction(TOptional<EGHBuildAction> Action, TOptional<FGHPartSpec> Part)
{
    if (BlueprintActive() && (Action || !Blueprints->Browsing())) Blueprints->Close();
    ClearSelection();
    ChangeTool(Action, Part);
}

FReply SGHPlanetView::SelectAction(EGHBuildAction Action, bool bKeepBagOpen)
{
    if (!CanBuild() || (Action == EGHBuildAction::Winch && !Walker->WinchTool())) return FReply::Handled();
    SetBuildAction(Action);
    if (bKeepBagOpen) return FReply::Handled();
    if (Modes.BagOpen()) return CloseForTool(UsesLookCamera());
    if (IsMouseLook()) return MouseLook(false);
    return FReply::Handled().SetUserFocus(SharedThis(this));
}

FReply SGHPlanetView::ControlWinch(EGHBuildAction Action)
{
    if (!CanBuild() || !Walker->WinchTool() || Modes.Action() != EGHBuildAction::Winch) return FReply::Handled();
    const auto& Winch = Walker->WinchTool()->State();
    if (Winch.A.Id && (Action == EGHBuildAction::Release || Winch.B.Id))
    {
        PointerInput.CancelClick();
        Walker->Construction()->SubmitWinchControl(Action);
        ClearBuildPreview();
    }
    return FReply::Handled();
}

GH::Building::FBuildAlignment* SGHPlanetView::AlignmentTarget()
{
    if (!Camera.OnSurface() || !Walker.IsValid() || Modes.PanelOpen() || Camera.Controls.IsOrbiting()) return nullptr;
    if (BlueprintActive()) return Blueprints->AlignmentTarget();
    return Modes.Placing() && Construction.Alignment.Mode() != EGHBuildPattern::Span &&
        !Construction.Draft().Stroke && !Construction.Draft().Frozen && !PointerInput.IsPressed() ? &Construction.Alignment : nullptr;
}

bool SGHPlanetView::HandleAlignmentKey(const FKeyEvent& Event)
{
    const auto Key = Event.GetKey();
    if (Key != EKeys::R && Key != EKeys::G) return false;
    if (BuildAdjustment) return true;
    const auto* Target = AlignmentTarget();
    if (!Target) return false;
    if (!Event.IsRepeat())
    {
        if (Key == EKeys::R && Event.IsShiftDown()) InputBindings.ConsumeShift();
        BuildFocus.PinTarget();
        BuildAdjustment = FBuildAdjustment{Key, AimPoint(), FPlatformTime::Seconds() + .3, Target->TiltDegrees()};
        if (Key == EKeys::G && Target->CanGrip()) BuildAdjustment->GripDrag.Emplace(*Target->GripFrame());
    }
    return true;
}

void SGHPlanetView::EndBuildAdjustment()
{
    const bool bGrip = IsBuildAdjusting(EKeys::G);
    BuildAdjustment.Reset();
    if (!bGrip) return;
    // 环视、失焦或切换工具时可能已取不到原调整目标。临时抓点只在手势期间有效。
    Construction.Alignment.ResetGrip();
    if (Blueprints) Blueprints->ResetGrip();
    // 已起按的拖建用起点请求里的抓点完成本次施工。
    if (HoldingStroke()) return;
    BuildFocus.Unlock();
    RefreshAlignment();
}

void SGHPlanetView::MoveBuildAdjustment(FVector2D Delta, bool bFine, double Wheel)
{
    auto* Target = AlignmentTarget();
    if (!Target || (Delta.IsNearlyZero() && Wheel == 0.)) return;
    auto& Gesture = *BuildAdjustment;
    Gesture.Travel += Delta;
    if (Gesture.Key == EKeys::G)
    {
        if (FPlatformTime::Seconds() <= Gesture.TapUntil && Gesture.Travel.SizeSquared() < 9.) return;
        Gesture.TapUntil = 0.;
        if (!Gesture.GripDrag) return;
        const auto View = Camera.Projection();
        const auto Shift = View.WorldDelta(Gesture.GripDrag->Frame.Point,Gesture.Travel);
        Gesture.Travel = FVector2D::ZeroVector;
        if (Shift.IsZero()) return;
        Target->AdjustGrip(*Gesture.GripDrag,View.Eye,Shift);
    }
    else
    {
        // 滚轮和横拖各自累积余量，轻微晃动不会抵消下一格滚轮。
        Gesture.Wheel += Wheel;
        const bool bScroll = Wheel != 0.;
        double& Pending = bScroll ? Gesture.Wheel : Gesture.Travel.X;
        const double Step = bScroll ? 1. : 16.;
        const int32 Steps = FMath::TruncToInt(Pending / Step);
        if (bScroll || Steps) Gesture.TapUntil = 0.;
        if (!Steps) return;
        Pending -= Steps * Step;
        const int32 Degrees = Steps * (bFine ? 1 : 15) * (Preferences->On(GH::Options::EId::Reverse) ? -1 : 1);
        Target->Tilt(Degrees);
        // 倾角只在 0～90° 之间，本次转动量保留方向和越过直角后的累计值。
        Gesture.TurnDegrees += Degrees;
        Gesture.TiltDegrees = Target->TiltDegrees();
    }
    RefreshAlignment();
}

void SGHPlanetView::RefreshAlignment()
{
    if (BlueprintActive()) Blueprints->RefreshAlignment();
    else
    {
        Buildings.Outlines.Invalidate();
        Construction.ClearPreview();
    }
}

FReply SGHPlanetView::NextJoint()
{
    if (Construction.NextJoint()) ClearBuildPreview();
    return FReply::Handled();
}

int32 SGHPlanetView::SubmitPlacement(const FGHBuildRequest& Request)
{
    if (!Walker.IsValid()) return 0;
    const int32 Operation = Placements.Submit(*Walker.Get(), Request);
    if (Operation) UnlockPlacement();
    return Operation;
}

GH::Building::FConstructionTarget SGHPlanetView::BuildTarget(bool bPassive)
{
    return {Construction, BuildFocus, *Walker.Get(), *Walker->Construction(), Camera, *Preferences, Buildings,
        BrushHint, bPassive, BlockGun.Shell()};
}

void SGHPlanetView::ClearBuildPreview()
{
    if (!BlueprintControlsInput()) BuildFocus.ClearUnpinned();
    Construction.Alignment.ObserveGrip({});
    Construction.ClearPreview();
    Buildings.ClearPreview();
}

FReply SGHPlanetView::SampleConstruction()
{
    using namespace GH::Building;
    if (!Walker.IsValid() || !Walker->Construction() || Construction.Draft().Stroke || EntryDrag().Pulling() || PointerInput.IsPressed() ||
        (BlueprintActive() && (!Blueprints->Quick() || Blueprints->Held()))) return FReply::Handled();
    FVector Eye, Aim;
    FHitResult Hit;
    auto* World = Walker->GetWorld();
    const auto* State = World->GetGameState<AGHGalaxyGameState>();
    const auto Area = Walker->Construction()->GetBuildArea();
    if (!State || !State->Planet().Structures().IsReady() || !AimRay(AimPoint(), Eye, Aim)) return FReply::Handled();
    const auto Ray = Walker->Construction()->TracePlacement(Eye,Aim,Hit);
    if (Ray == EPlacement::Pending || Ray == EPlacement::Obstructed) return SelectUnavailable(BuildText::Reason(Ray));
    if (Ray != EPlacement::Ready && Ray != EPlacement::TooFar) return FReply::Handled();
    const auto* Box = Cast<UGHBuildingBox>(Hit.GetComponent());
    if (!Box || !State->Planet().Structures().Pieces().IsValidIndex(Box->PieceIndex)) return FReply::Handled();
    if (!Area.Contains(Hit.ImpactPoint)) return SelectUnavailable(BuildText::Reason(EPlacement::TooFar));
    const auto& Piece = State->Planet().Structures().Pieces()[Box->PieceIndex];
    if (!Piece.Fixed() || !Piece.Owns(Box)) return FReply::Handled();
    if (Piece.Kind != EPart::Module) return FReply::Handled();
    if (Blueprints && (!Piece.AssemblyPath.IsEmpty() || Piece.DesignShape().Edited()))
        return Blueprints->SampleGroup(Piece);
    if (!CanBuild()) return FReply::Handled();
    UnlockPlacement();
    FGHPartSpec Stock;
    Stock.Shape = Piece.Spec.Shape;
    Stock.Material = Piece.Spec.Material;
    Stock.Finish = Piece.Spec.Finish;
    auto Reply = UseEntry(GH::Pack::EEntry::Stock, false, Stock);
    Construction.Sample(Piece);
    ClearBuildPreview();
    BrushHint = ActiveTool();
    return Reply;
}

FReply SGHPlanetView::BeginConstruction()
{
    using namespace GH::Building;
    if (!Walker.IsValid() || !Walker->Construction() || !Camera.Active() || Placements.Pending())
        return FReply::Handled();
    if (Construction.Draft().Frozen) return ConfirmStock();
    if (Modes.Placing() && Construction.Alignment.Mode() == EGHBuildPattern::Span)
    {
        FVector Eye, Direction;
        if (!PlacementRay(PointerInput.PressPoint, Eye, Direction) || !BuildTarget().PickSpan(Eye, Direction))
            return FReply::Handled();
        if (Construction.Draft().Anchor) UnlockPlacement();
        else
        {
            RefreshSpanControls();
            return MouseLook(false);
        }
        return FReply::Handled();
    }
    const auto Result = Construction.Press(Modes.Action(), PointerInput.PressPoint,
        [this](FGHBuildRequest& Start) { AimBrush(PointerInput.PressPoint, &Start); });
    if (Result == EStrokeResult::Freeze) return MouseLook(false);
    return Result == EStrokeResult::Drag ? CapturePress() : FReply::Handled();
}

FReply SGHPlanetView::EndConstruction()
{
    using namespace GH::Building;
    const auto Result = Construction.Release(HasMouseCapture() && Walker.IsValid(),
        [this] { AimBrush(LastPoint); });
    if (Result == EStrokeResult::Submit) SubmitPlacement(*Construction.Shown());
    else if (Result == EStrokeResult::Freeze) UnlockPlacement();
    else if (Result == EStrokeResult::Stale) BrushHint = BuildText::Reason(EPlacement::Stale);
    ClearBuildPreview();
    return FinishToolPress(Result == EStrokeResult::Freeze);
}

FReply SGHPlanetView::ConfirmStock()
{
    if (!Camera.Active() || !UsingBuildView() || Placements.Pending()) return FReply::Handled();
    if (Construction.Confirm([this](const FGHBuildRequest& Request) { BuildTarget().PreviewStock(Request); }) &&
        SubmitPlacement(*Construction.Shown()))
    {
        Construction.ResetIntent();
        ClearBuildPreview();
    }
    return FReply::Handled().SetUserFocus(SharedThis(this));
}
