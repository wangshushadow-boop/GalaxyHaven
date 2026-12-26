#include "Planet/SGHPlanetView.h"
#include "HAL/IConsoleManager.h"
#include "Settings/GHRuleDefaults.h"
#include "Building/GHWinch.h"
#include "Building/GHPartShape.h"
#include "Building/SGHBlueprintPanel.h"
#include "Debug/GHDebug.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "GameFramework/PlayerController.h"
#include "Planet/GHPlanetCharacter.h"

#define LOCTEXT_NAMESPACE "GHPlanet"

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

namespace GH::Building
{
    // 选轴固定在建筑坐标系。把增量转回预设姿态的局部空间，换轴时无需分解欧拉角。
    static FQuat Preset(int32 Turns)
    {
        return Module::Orientation(uint8(Turns % 4 * 6 + Turns / 4));
    }

    static FVector RotationAxis(int32 Axis)
    {
        FVector Unit = FVector::ZeroVector;
        Unit[Axis] = 1.;
        return Unit;
    }

    void FBuildAlignment::RotateDegrees(int32 Degrees)
    {
        if (Axis == 2 && Degrees % 90 == 0)
        {
            Turns = Turns / 4 * 4 + (Turns % 4 + Degrees / 90 % 4 + 4) % 4;
            return;
        }
        const FVector Local = Preset(Turns).UnrotateVector(RotationAxis(Axis));
        Twist = (FQuat(Local, FMath::DegreesToRadians(double(Degrees))) * Twist).GetNormalized();
    }

    double FBuildAlignment::AngleDegrees() const
    {
        const FQuat Offset = Preset(Turns) * VisibleTwist() * Module::Orientation(uint8(Turns / 4)).Inverse();
        return FRotator::NormalizeAxis(FMath::RadiansToDegrees(Offset.GetTwistAngle(RotationAxis(Axis))));
    }

    double FBuildAlignment::TiltDegrees() const
    {
        // 方材长轴为自身 Z 轴。取与建筑竖直方向的锐角，调换两端不改变倾角。
        const double Vertical = (Preset(Turns) * VisibleTwist()).GetAxisZ().Z;
        return FMath::RadiansToDegrees(FMath::Acos(FMath::Min(1.,FMath::Abs(Vertical))));
    }
}

void SGHPlanetView::ConfigureBuildTools(UWorld& World)
{
    if (auto* Store = World.GetSubsystem<UGHDebugTuning>())
    {
        BindBuildInput(*Store, EGHParam::BuildReply, BuildReplySeconds);
        BindBuildInput(*Store, EGHParam::BuildPixels, BuildMovePixels);
    }
}

void SGHPlanetView::SetBuildAction(EGHBuildAction Action)
{
    // 左键未松开时切换工具，不能用旧点击提交新工具下一帧的预览。
    PointerState.CancelClick();
    BuildRotation.Reset();
    StrokeStart.Reset();
    Construction.FocusPoint.Reset();
    Construction.ResetIntent();
    PendingShot = 0;
    HitFlash = 0;
    ActionMode = Action;
    if (Action == EGHBuildAction::Place) Placement.Axis = GH::Building::FBuildAlignment::StockAxis;
    SurfacePoint.Reset();
    ClearBrush();
    if (Walker.IsValid() && bBuilding) Walker->Equip(EGHHeldItem::Empty);
    ClearBuildPreview();
}

FReply SGHPlanetView::SelectAction(EGHBuildAction Action)
{
    bBuilding = true;
    SetBuildAction(Action);
    if (bBagOpen)
    {
        bBagOpen = false;
        return MouseLook(bResumeLook);
    }
    return FReply::Handled().SetUserFocus(SharedThis(this));
}

FReply SGHPlanetView::ControlWinch(EGHBuildAction Action)
{
    if (Walker.IsValid() && ActionMode == EGHBuildAction::Winch)
    {
        const auto& Winch = Walker->GetWinch();
        if (Winch.A.Id && (Action == EGHBuildAction::Release || Winch.B.Id))
            Walker->SubmitWinchControl(Action);
    }
    return SelectAction(ActionMode);
}

GH::Building::FBuildAlignment* SGHPlanetView::RotationTarget()
{
    if (!bWalking || !Walker.IsValid() || bBagOpen || bCampOpen || PointerState.IsOrbiting()) return nullptr;
    if (BlueprintActive()) return Blueprints->RotationTarget();
    return bBuilding && ActionMode == EGHBuildAction::Place && Placement.Pattern != EGHBuildPattern::Span &&
        !StrokeStart && !Construction.Frozen && !PointerState.IsPressed() ? &Placement : nullptr;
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
        if (auto* Target = RotationTarget()) Target->Axis = Axis;
        if (BlueprintActive()) Blueprints->RefreshRotation();
    }
    return true;
}

void SGHPlanetView::RotateBuild(int32 Degrees)
{
    auto* Target = RotationTarget();
    if (!Target || !Degrees) return;
    if (BuildRotation) BuildRotation->TapUntil = 0.;
    // 红框也有实际朝向。只在转动时接管，单独选轴不打断自动拼接。
    if (Target == &Placement)
    {
        Placement.Twist = Placement.VisibleTwist();
        Placement.PreviewTwist.Reset();
        Placement.bManualRotation = true;
    }
    Target->RotateDegrees(Preferences->On(GH::Options::EId::Reverse) ? -Degrees : Degrees);
    if (BlueprintActive()) Blueprints->RefreshRotation();
    else
    {
        Construction.Outlines.Invalidate();
        BuildPreview.Reset();
    }
}

FReply SGHPlanetView::AlignBuild(GH::Building::EAlignmentCommand Command)
{
    if (StrokeStart || Construction.Frozen || (!bPulling && ActionMode != EGHBuildAction::Place)) return FReply::Handled();
    using namespace GH::Building;
    const auto Previous = Preset(Placement.Turns);
    Placement.Adjust(Command, FBuildAlignment::StockAxis);
    if (Command == EAlignmentCommand::Axis || Command == EAlignmentCommand::Flip)
    {
        // 在当前可见方材的局部坐标中换向，水平或斜接的方材也能正确调换两端。
        const auto Delta = Previous.Inverse()*Preset(Placement.Turns);
        Placement.Twist = (Delta.Inverse()*Placement.VisibleTwist()*Delta).GetNormalized();
        Placement.bManualRotation = true;
    }
    ClearBuildPreview();
    if (bPulling) AimEntry(LastPoint);
    else if (SurfacePoint) AimBrush(*SurfacePoint,false);
    return FReply::Handled().SetUserFocus(SharedThis(this));
}

FReply SGHPlanetView::RotatePart(int32 Step)
{
    if (StrokeStart || Construction.Frozen) return FReply::Handled();
    if (ActionMode == EGHBuildAction::StrikeJoint)
    {
        JointIndex = (JointIndex + Step + JointCount) % JointCount;
        return SelectAction(ActionMode);
    }
    RotateBuild(Step * 90);
    return FReply::Handled().SetUserFocus(SharedThis(this));
}

int32 SGHPlanetView::SubmitPlacement(const FGHBuildRequest& Request)
{
    if (Placements.Pending() || !Walker.IsValid()) return 0;
    const int32 Operation = Walker->SubmitBuild(Request);
    if (Operation)
        Placements.Await(Operation, FPlatformTime::Seconds() + GH::Debug::Read(Player->GetWorld(), EGHParam::BuildReply));
    return Operation;
}

#undef LOCTEXT_NAMESPACE
