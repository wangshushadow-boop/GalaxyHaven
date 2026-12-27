#include "Planet/SGHPlanetView.h"
#include "Building/GHBuildText.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Materials/MaterialInterface.h"
#include "Camera/CameraActor.h"
#include "Building/GHConstructionTarget.h"
#include "HAL/IConsoleManager.h"
#include "Settings/GHRuleDefaults.h"
#include "Building/GHWinch.h"
#include "Building/GHPartShape.h"
#include "Building/SGHBlueprintPanel.h"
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
    ClearSelection();
    Modes.SetTool(Action);
    PointerState.CancelClick();
    ResetBuildView(Modes.Building());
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
    return FReply::Handled().SetUserFocus(SharedThis(this));
}

FReply SGHPlanetView::ControlWinch(EGHBuildAction Action)
{
    if (!CanBuild() || Modes.Action() != EGHBuildAction::Winch) return FReply::Handled();
    const auto& Winch = Walker->WinchTool().State();
    if (Winch.A.Id && (Action == EGHBuildAction::Release || Winch.B.Id))
    {
        PointerState.CancelClick();
        Walker->Construction().SubmitWinchControl(Action);
        ClearBuildPreview();
    }
    return FReply::Handled();
}

GH::Building::FBuildAlignment* SGHPlanetView::RotationTarget()
{
    if (!bWalking || !Walker.IsValid() || Modes.PanelOpen() || PointerState.IsOrbiting()) return nullptr;
    if (BlueprintActive()) return Blueprints->RotationTarget();
    return Modes.Placing() && Construction.Alignment.Mode() != EGHBuildPattern::Span &&
        !Construction.Draft().Stroke && !Construction.Draft().Frozen && !PointerState.IsPressed() ? &Construction.Alignment : nullptr;
}

bool SGHPlanetView::HandleRotationKey(const FKeyEvent& Event)
{
    const FKey Key = Event.GetKey();
    if (Key == EKeys::R)
    {
        if (BuildRotation) return true;
        if (!RotationTarget()) return false;
        if (!Event.IsRepeat())
        {
            BuildRotation = FBuildRotation{AimPoint(), FPlatformTime::Seconds() + .3};
            if (BlueprintActive()) Blueprints->RefreshRotation();
        }
        return true;
    }
    if (!BuildRotation) return false;
    if (Key == EKeys::LeftShift || Key == EKeys::RightShift)
    {
        BuildRotation->TapUntil = 0.;
        return true;
    }
    const int32 Axis = Key == EKeys::X ? 0 : Key == EKeys::Y ? 1 : Key == EKeys::Z ? 2 : INDEX_NONE;
    if (Axis == INDEX_NONE) return false;
    if (!Event.IsRepeat())
    {
        BuildRotation->TapUntil = 0.;
        if (auto* Target = RotationTarget()) Target->SelectAxis(Axis);
        if (BlueprintActive()) Blueprints->RefreshRotation();
    }
    return true;
}

void SGHPlanetView::RotateBuild(int32 Degrees)
{
    auto* Target = RotationTarget();
    if (!Target || !Degrees) return;
    if (BuildRotation) BuildRotation->TapUntil = 0.;
    Target->RotateDegrees(Preferences->On(GH::Options::EId::Reverse) ? -Degrees : Degrees);
    if (BlueprintActive()) Blueprints->RefreshRotation();
    else
    {
        Buildings.Outlines.Invalidate();
        Construction.ClearPreview();
    }
}

FReply SGHPlanetView::AlignBuild(GH::Building::EAlignmentCommand Command)
{
    if (Construction.Draft().Stroke || Construction.Draft().Frozen || (!EntryDrag().Pulling() && Modes.Action() != EGHBuildAction::Place)) return FReply::Handled();
    Construction.Alignment.AdjustStock(Command);
    ClearBuildPreview();
    if (EntryDrag().Pulling()) AimEntry(LastPoint);
    else if (LastBuildPoint) AimBrush(*LastBuildPoint);
    return FReply::Handled().SetUserFocus(SharedThis(this));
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
    return {Construction, BuildFocus, *Walker.Get(), *Camera.Get(), *Preferences, Buildings,
        TerrainMaterial.Get(), BrushHint, bPassivePreview, IsBuildRotating(), BlockGun.Shell()};
}

void SGHPlanetView::ClearBuildPreview()
{
    if (!BlueprintActive()) BuildFocus.ClearUnpinned();
    Construction.ClearPreview();
    Buildings.ClearPreview();
}

void SGHPlanetView::UpdateSection()
{
    const auto& Focus = BuildFocus.Target();
    if (UsingBuildView() && Buildings.bSection && Focus && Camera.IsValid() && HasKeyboardFocus())
    {
        if (const auto* State = Walker->GetWorld()->GetGameState<AGHGalaxyGameState>())
            return Buildings.Section.Update(*State,Focus->Point,Camera->GetActorLocation(),Focus->TargetId);
    }
    Buildings.Section.Restore();
}

FReply SGHPlanetView::SampleConstruction()
{
    using namespace GH::Building;
    if (!Walker.IsValid() || Construction.Draft().Stroke || EntryDrag().Pulling() || PointerState.IsPressed() ||
        (BlueprintActive() && (!Blueprints->Quick() || Blueprints->Held()))) return FReply::Handled();
    FVector Eye, Aim;
    FHitResult Hit;
    auto* World = Walker->GetWorld();
    const auto* State = World->GetGameState<AGHGalaxyGameState>();
    const auto Area = Walker->Construction().GetBuildArea();
    if (!State || !State->Structures().IsReady() || !AimRay(AimPoint(), Eye, Aim) ||
        !World->LineTraceSingleByChannel(Hit, Eye, Eye + Area.TraceLengthCm() * Aim, ECC_Visibility,
            FCollisionQueryParams(SCENE_QUERY_STAT(BuildSample),true,Walker.Get()))) return FReply::Handled();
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

FReply SGHPlanetView::BeginConstruction(const FPointerEvent& Mouse)
{
    using namespace GH::Building;
    if (!Walker.IsValid() || !Camera.IsValid() || Construction.Draft().Stroke || Placements.Pending() ||
        (!IsMouseLook() && !IsWorldPoint(Mouse.GetScreenSpacePosition()))) return FReply::Handled();
    const bool bLook = BeginToolPress(Mouse);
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
    return Result == EStrokeResult::Drag && !bLook ? CapturePress() : FReply::Handled();
}

FReply SGHPlanetView::EndConstruction(const FPointerEvent& Mouse)
{
    using namespace GH::Building;
    const bool bLook = IsMouseLook();
    const FVector2D End = bLook ? LastPoint : FVector2D(Mouse.GetScreenSpacePosition());
    const auto Result = Construction.Release(HasMouseCapture() && Walker.IsValid(),
        [this, End] { AimBrush(End); });
    if (Result == EStrokeResult::Submit) SubmitPlacement(*Construction.Shown());
    else if (Result == EStrokeResult::Freeze) UnlockPlacement();
    else if (Result == EStrokeResult::Stale) BrushHint = BuildText::Reason(EPlacement::Stale);
    ClearBuildPreview();
    return FinishToolPress(bLook, Result == EStrokeResult::Freeze);
}

FReply SGHPlanetView::ConfirmStock()
{
    if (!Walker.IsValid() || !Camera.IsValid() || Placements.Pending()) return FReply::Handled();
    if (Construction.Confirm([this](const FGHBuildRequest& Request) { BuildTarget().PreviewStock(Request); }) &&
        SubmitPlacement(*Construction.Shown()))
    {
        Construction.ResetIntent();
        ClearBuildPreview();
    }
    return FReply::Handled().SetUserFocus(SharedThis(this));
}
