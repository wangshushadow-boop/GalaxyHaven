#include "UI/Surface/SGHPlanetView.h"
#include "UI/Building/GHBuildText.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Materials/MaterialInterface.h"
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
    // 左键未松开时切换工具，不能用旧点击提交新工具下一帧的预览。
    const double PreviousLength = !Modes.Building() || Modes.Placing() ? Construction.Draft().LengthCm : 0.;
    if (BlueprintActive() && (Action || !Blueprints->Browsing())) Blueprints->Close();
    ClearSelection();
    Modes.SetTool(Action);
    Camera.Controls.CancelClick();
    ResetBuildView();
    BlockGun = {};
    if (Part) Construction.SelectPart(*Part, PreviousLength);
    else
    {
        Construction.ResetIntent();
        if (!Action) Construction.Alignment = {};
    }
    LastBuildPoint.Reset();
    ClearBrush();
    SyncBuildSession();
    if (Walker.IsValid() && Modes.Building()) Walker->Hands().EquipEntry(GH::Pack::EEntry::Empty);
    ClearBuildPreview();
}

FReply SGHPlanetView::SelectAction(EGHBuildAction Action, bool bKeepBagOpen)
{
    if (!CanBuild()) return FReply::Handled();
    SetBuildAction(Action);
    if (bKeepBagOpen) return FReply::Handled();
    if (Modes.BagOpen()) return CloseForTool(UsesLookCamera());
    if (IsMouseLook()) return MouseLook(false);
    return FReply::Handled().SetUserFocus(SharedThis(this));
}

FReply SGHPlanetView::ControlWinch(EGHBuildAction Action)
{
    if (!CanBuild() || Modes.Action() != EGHBuildAction::Winch) return FReply::Handled();
    const auto& Winch = Walker->WinchTool().State();
    if (Winch.A.Id && (Action == EGHBuildAction::Release || Winch.B.Id))
    {
        Camera.Controls.CancelClick();
        Walker->Construction().SubmitWinchControl(Action);
        ClearBuildPreview();
    }
    return FReply::Handled();
}

GH::Building::FBuildAlignment* SGHPlanetView::AlignmentTarget()
{
    if (!Camera.OnSurface() || !Walker.IsValid() || Modes.PanelOpen() || Camera.Controls.IsOrbiting()) return nullptr;
    if (BlueprintActive()) return Blueprints->AlignmentTarget();
    return Modes.Placing() && Construction.Alignment.Mode() != EGHBuildPattern::Span &&
        !Construction.Draft().Stroke && !Construction.Draft().Frozen && !Camera.Controls.IsPressed() ? &Construction.Alignment : nullptr;
}

bool SGHPlanetView::HandleAlignmentKey(const FKeyEvent& Event)
{
    const auto Key = Event.GetKey();
    if (IsBuildAdjusting(EKeys::R) && (Key == EKeys::LeftShift || Key == EKeys::RightShift))
    {
        BuildAdjustment->TapUntil = 0.;
        return true;
    }
    if (Key != EKeys::R && Key != EKeys::G) return false;
    if (BuildAdjustment) return true;
    const auto* Target = AlignmentTarget();
    if (!Target) return false;
    if (!Event.IsRepeat())
    {
        BuildFocus.PinTarget();
        BuildAdjustment = FBuildAdjustment{Key, AimPoint(), FPlatformTime::Seconds() + .3, Target->TiltAxis()};
    }
    return true;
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
        if (!Target->CanGrip()) return;
        // 在抓取点深度把鼠标位移换算成构件位移，接触约束由单件与组合共用的对齐逻辑处理。
        const auto View = Camera.Projection();
        if (!View) return;
        const double Depth = View.Depth(Target->GetGripPoint());
        const double Pixels = View.AbsolutePixelsPerDepth();
        if (Depth <= 0. || Pixels <= 0.) return;
        Target->AdjustGrip((View.Right * Gesture.Travel.X - View.Up * Gesture.Travel.Y) *
            (Depth / Pixels));
        Gesture.Travel = FVector2D::ZeroVector;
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
        const int32 Degrees = Steps * (bFine ? 1 : 15);
        Target->Tilt(Gesture.TiltAxis,Preferences->On(GH::Options::EId::Reverse) ? -Degrees : Degrees);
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

GH::Building::FConstructionTarget SGHPlanetView::BuildTarget()
{
    return {Construction, BuildFocus, *Walker.Get(), Camera, *Preferences, Buildings,
        TerrainMaterial.Get(), BrushHint, bPassivePreview, BlockGun.Shell()};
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
    if (!Walker.IsValid() || Construction.Draft().Stroke || EntryDrag().Pulling() || Camera.Controls.IsPressed() ||
        (BlueprintActive() && (!Blueprints->Quick() || Blueprints->Held()))) return FReply::Handled();
    FVector Eye, Aim;
    FHitResult Hit;
    auto* World = Walker->GetWorld();
    const auto* State = World->GetGameState<AGHGalaxyGameState>();
    const auto Area = Walker->Construction().GetBuildArea();
    if (!State || !State->Structures().IsReady() || !AimRay(AimPoint(), Eye, Aim)) return FReply::Handled();
    const auto Ray = Walker->TraceSite(Eye,Aim,Hit,AGHPlanetCharacter::ESiteTrace::Construction);
    if (Ray == GH::Planet::EBrushResult::Pending) return SelectUnavailable(BuildText::Reason(EPlacement::Pending));
    if (Ray != GH::Planet::EBrushResult::Ready && Ray != GH::Planet::EBrushResult::TooFar) return FReply::Handled();
    const auto* Box = Cast<UGHBuildingBox>(Hit.GetComponent());
    if (!Box || !State->Structures().Pieces().IsValidIndex(Box->PieceIndex)) return FReply::Handled();
    if (!Area.Contains(Hit.ImpactPoint)) return SelectUnavailable(BuildText::Reason(EPlacement::TooFar));
    const auto& Piece = State->Structures().Pieces()[Box->PieceIndex];
    if (!Piece.Fixed() || !Piece.Owns(Box)) return FReply::Handled();
    if (Piece.Kind != EPart::Module) return FReply::Handled();
    if (!Piece.AssemblyPath.IsEmpty() && Blueprints) return Blueprints->SampleGroup(Piece);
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
    if (!Walker.IsValid() || !Camera.Actor() || Placements.Pending() || !IsWorldPoint(PressPoint))
        return FReply::Handled();
    if (Construction.Draft().Frozen) return ConfirmStock();
    if (Modes.Placing() && Construction.Alignment.Mode() == EGHBuildPattern::Span)
    {
        FVector Eye, Direction;
        if (!PlacementRay(PressPoint, Eye, Direction) || !BuildTarget().PickSpan(Eye, Direction))
            return FReply::Handled();
        if (Construction.Draft().Anchor) UnlockPlacement();
        else
        {
            RefreshSpanControls();
            return MouseLook(false);
        }
        return FReply::Handled();
    }
    const auto Result = Construction.Press(Modes.Action(), PressPoint,
        [this](FGHBuildRequest& Start) { AimBrush(PressPoint, &Start); });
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
