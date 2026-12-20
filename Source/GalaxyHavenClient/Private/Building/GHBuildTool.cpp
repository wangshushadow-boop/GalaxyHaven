#include "Planet/SGHPlanetView.h"
#include "HAL/IConsoleManager.h"
#include "Settings/GHRuleDefaults.h"
#include "Building/GHWinch.h"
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
            const double Local = !FMath::IsFinite(Value) || Value == float(Initial)
                ? Initial : FMath::Clamp(double(Value), Def.Min, Def.Max);
            Store.SetBaseline(Id, Store.Configured(Id, Local));
        };
        auto& Changed = Variable->OnChangedDelegate();
        if (!Changed.IsBoundToObject(&Store)) Changed.AddWeakLambda(&Store, Refresh);
        Refresh(Variable.AsVariable());
    }

    // 仅影响本地发起下一笔施工的节奏。权威范围和高度使用家园下发的配置。
    TAutoConsoleVariable<float> BuildRepeatSeconds(TEXT("gh.Build.RepeatSeconds"), float(GH::Defaults::BuildRepeat),
        TEXT("连续放置最小间隔（秒）"));
    TAutoConsoleVariable<float> BuildReplySeconds(TEXT("gh.Build.ReplySeconds"), float(GH::Defaults::BuildReply),
        TEXT("超时后停止连续施工并释放输入（秒）"));
    TAutoConsoleVariable<float> BuildMovePixels(TEXT("gh.Build.MovePixels"), float(GH::Defaults::BuildPixels),
        TEXT("自由光标连放最小移动量（像素）"));
    TAutoConsoleVariable<float> BuildGroundMoveCm(TEXT("gh.Build.GroundMoveCm"), float(GH::Defaults::BuildGround),
        TEXT("地基连放最小命中点间距（厘米）"));
}

void SGHPlanetView::ConfigureBuildTools(UWorld& World)
{
    if (auto* Store = World.GetSubsystem<UGHDebugTuning>())
    {
        BindBuildInput(*Store, EGHParam::BuildRepeat, BuildRepeatSeconds);
        BindBuildInput(*Store, EGHParam::BuildReply, BuildReplySeconds);
        BindBuildInput(*Store, EGHParam::BuildPixels, BuildMovePixels);
        BindBuildInput(*Store, EGHParam::BuildGround, BuildGroundMoveCm);
    }
}

FReply SGHPlanetView::SelectPart(GH::Building::EPart Kind)
{
    Part = Kind;
    Placement = {};
    return SelectAction(EGHBuildAction::Place);
}

void SGHPlanetView::SetBuildAction(EGHBuildAction Action)
{
    // 左键未松开时切换工具，不能用旧点击提交新工具下一帧的预览。
    PointerState.CancelClick();
    StrokeStart.Reset();
    Placements.Release();
    PendingShot = 0;
    HitFlash = 0;
    Placement.ReleaseSnap();
    ActionMode = Action;
    ClearBrush();
    if (Walker.IsValid() && bBuilding) Walker->Equip(EGHHeldItem::Empty);
    ClearBuildPreview();
}

FReply SGHPlanetView::SelectAction(EGHBuildAction Action)
{
    if (bBagOpen) bBuilding = true;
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

FText SGHPlanetView::GridModeName() const
{
    if (ActionMode == EGHBuildAction::Fill) return LOCTEXT("GridFill","框填");
    if (ActionMode == EGHBuildAction::Erase) return LOCTEXT("GridErase","框擦");
    return LOCTEXT("GridLine","连铺");
}

FReply SGHPlanetView::SelectOpening(EOpening Shape)
{
    Opening = Shape;
    return SelectAction(EGHBuildAction::Cut);
}

int32 SGHPlanetView::SlotCount(GH::Building::EPart Kind)
{
    using GH::Building::EPart;
    // 角柱与边中柱分别在四个同类位置间换位，任意角位都能转两次选对角。
    if (Kind == EPart::Post || Kind == EPart::Wall || Kind == EPart::Beam) return 4;
    return 0;
}

bool SGHPlanetView::FreePlacement(GH::Building::EPart Kind)
{
    using GH::Building::EPart;
    return Kind == EPart::Foundation || Kind == EPart::Fence || Kind == EPart::Decor;
}

void SGHPlanetView::AdjustPlacement(GH::Building::EPart Kind, int32 Step, bool bRotate, bool bLift)
{
    using namespace GH::Building;
    if (!Walker.IsValid() || Kind == EPart::Stairs) return;
    auto& Input = ActivePlacement();
    const int32 Count = SlotCount(Kind);
    const int32 Degrees = TurnStep(Kind);
    if (!bLift && Preferences->On(GH::Options::EId::Reverse)) Step=-Step;
    if (bLift)
    {
        if (Kind != EPart::Foundation || Input.TargetId) return;
        Input.LiftSteps = FMath::Clamp(Input.LiftSteps + Step, 0, Tuning(*Walker->GetWorld()).MaxLiftSteps);
    }
    else if (FreePlacement(Kind))
    {
        if (Kind == EPart::Foundation && Input.TargetId) return;
        Input.Turns = (Input.Turns + Step * (Degrees / 15) + 24) % 24;
    }
    else if (Count && (!bRotate || Kind == EPart::Wall))
    {
        if (Kind == EPart::Wall) Step *= Degrees / 90;
        // 同一帧的多次滚轮事件也须从刚选的接点继续切换。
        const int32 Slot = Input.PreferredSlot != INDEX_NONE ? Input.PreferredSlot : Input.LastSlot;
        if (Slot == INDEX_NONE)
        {
            if (Kind == EPart::Wall) Input.Turns = (Input.Turns + Step + 4) % 4;
            return;
        }
        const int32 First = Slot / Count * Count;
        Input.PreferredSlot = First + (Slot + Step + Count) % Count;
    }
    else
    {
        const int32 Increment = Degrees / 15;
        if (Count && Input.PreferredSlot == INDEX_NONE) Input.PreferredSlot = Input.LastSlot;
        Input.Rotation = (Input.Rotation + Step * Increment + 24) % 24;
    }
    ClearBuildPreview();
}

FReply SGHPlanetView::RotatePart(int32 Step, bool bRotate, bool bLift)
{
    if (ActionMode == EGHBuildAction::StrikeJoint)
    {
        JointIndex = 1 - JointIndex;
        return SelectAction(ActionMode);
    }
    if (ActionMode == EGHBuildAction::Cut)
    {
        constexpr int32 Count = int32(EOpening::Arch) + 1;
        return SelectOpening(EOpening((int32(Opening) + Step + Count) % Count));
    }
    if (IsGridTool())
    {
        constexpr EGHBuildAction Modes[] = {EGHBuildAction::Line, EGHBuildAction::Fill, EGHBuildAction::Erase};
        const int32 Index = ActionMode == EGHBuildAction::Line ? 0 : ActionMode == EGHBuildAction::Fill ? 1 : 2;
        return SelectAction(Modes[(Index + Step + 3) % 3]);
    }
    if (!Placements.Held()) AdjustPlacement(Part, Step, bRotate, bLift);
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

const FGHWallCatalog* SGHPlanetView::WallOptions() const
{
    const auto* State = Walker.IsValid() ? Walker->GetWorld()->GetGameState<AGHGalaxyGameState>() : nullptr;
    return State && State->GetWallCatalog().Version ? &State->GetWallCatalog() : nullptr;
}

void SGHPlanetView::ContinuePlacement()
{
    if (!Placements.Ready(Walker->GetBuildReply(), BuildPreview, FPlatformTime::Seconds())) return;
    const auto Point = AimPoint();
    // 自由光标也必须主动移到新位置，避免相机自动避障时误触。
    if (PointerState.IsPressed() && (Point - PressPoint).SizeSquared() <=
        FMath::Square(GH::Debug::Read(Player->GetWorld(), EGHParam::BuildPixels))) return;
    const double GroundDistance = Part == GH::Building::EPart::Foundation ?
        GH::Debug::Read(Player->GetWorld(), EGHParam::BuildGround) : 0.;
    if (Placements.Moved(*BuildPreview, GroundDistance)) AimBrush(Point, true);
}

#undef LOCTEXT_NAMESPACE
