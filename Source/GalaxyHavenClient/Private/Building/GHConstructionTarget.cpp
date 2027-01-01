#include "Building/GHConstructionTarget.h"
#include "Algo/BinarySearch.h"
#include "Building/GHBuildingView.h"
#include "Settings/GHPlayerSettings.h"
#include "UI/Building/GHBuildText.h"
#include "Debug/Inspect/GHDebugPlacement.h"
#include "Camera/GHCamera.h"
#include "Engine/World.h"
#include "Misc/ScopeExit.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Planet/GHPlanetCharacter.h"

using namespace GH::Building;

void FConstructionTarget::AimPart(EGHBuildAction Action, FVector Eye, FVector Aim, FGHBuildRequest* Start)
{
    FGHBuildRequest Request;
    Request.Action = Action;
    Request.Eye = Eye;
    Request.Aim = Aim;
    if (Action == EGHBuildAction::Shorten)
    {
        FPiece Target;
        FGHBuildRequest Hit;
        const auto Result = Pawn.Construction().PreviewDismantle(Eye,Aim,Target,Hit);
        if (Result == EPlacement::TooFar && !Target.GroupId && Target.Kind == EPart::Module)
            return PreviewStock(Request,Start);
        if (Result != EPlacement::Ready || Target.GroupId || Target.Kind != EPart::Module)
        {
            BrushHint = Result == EPlacement::Ready || Result == EPlacement::Miss ?
                BuildText::Label(TEXT("请选择单根已安装的方材"), TEXT("Choose a single installed piece")) :
                BuildText::Reason(Result, Action);
            return Clear();
        }
        Tool.MeasureTrim(Target,Hit.Revision);
        if (Tool.Draft().MaxCm < Module::PitchCm)
        {
            BrushHint = BuildText::Label(TEXT("至少保留 20 cm"),TEXT("Keep at least 20 cm"));
            return Clear();
        }
        Request.LengthCm = Tool.Draft().MaxCm;
        Request.bCutStart = Tool.Draft().bCutStart;
    }
    else if (Action == EGHBuildAction::Place)
    {
        Request.Spec = Tool.Part();
        Request.bAutoStock = Tool.Part().Shape == EGHShape::None;
        Tool.Alignment.ApplyTo(Request, Tool.Draft().Stroke);
        if (!Tool.Draft().Stroke) Request.SnapTargets.X = Focus.SnapTarget();
        if (Tool.Alignment.Mode() == EGHBuildPattern::Span)
        {
            Request.Pattern = EGHBuildPattern::Span;
            if (!Tool.Draft().Anchor)
            {
                if (Buildings.Outlines.Reuse(bPassivePreview && !Start,Pawn,Request,false))
                {
                    BrushHint = Buildings.PreviewHint;
                    return;
                }
                Tool.ClearPreview();
                Buildings.HidePreview();
                FGHBuildRequest Point;
                const auto Result = Pawn.Construction().PreviewSpanPoint(Eye,Aim,Point,Request.SnapTargets.X);
                const bool bValid = Result == EPlacement::Ready;
                BrushHint = bValid || Result == EPlacement::Miss ?
                    BuildText::Label(TEXT("单击第一个接点"),TEXT("Pick first connection")) : BuildText::Reason(Result);
                if (Result == EPlacement::Miss || Result == EPlacement::Pending) return Clear();
                Focus.Track({Eye,Aim,Point.Hit,Point.TargetId});
                Buildings.PreviewHint = BrushHint;
                if (bValid && Settings.On(GH::Options::EId::Guides)) Buildings.Outlines.MarkSnap(Point.Hit,Camera);
                else Buildings.Outlines.MarkPoint(Point.Hit,bValid ? FLinearColor::White : FLinearColor::Red);
                Buildings.Outlines.ReportPreview(!bValid,TEXT("SpanPoint"),Result,{},Point);
                return Buildings.ShowPreview(Buildings.Outlines,true);
            }
            // 第一个接点已锁定。整段沿用选中它时的吸附模式，避免起点在复算时移动。
            Request.SnapTargets = FIntPoint(Tool.Draft().Anchor->SnapTargets.X,Focus.SnapTarget());
            Request.Eye = Tool.Draft().Anchor->Eye;
            Request.Aim = Tool.Draft().Anchor->Aim;
            Request.Drag = {Eye,Aim};
        }
        else Request.LengthCm = Tool.Draft().LengthCm;
    }
    PreviewStock(Request, Start);
}

void FConstructionTarget::PreviewStock(const FGHBuildRequest& Input, FGHBuildRequest* Start)
{
    const auto* State = Pawn.GetWorld()->GetGameState<AGHGalaxyGameState>();
    if (!State) return Clear();
    auto Intent = Input;
    if (Tool.Draft().Frozen)
    {
        if (Intent.Pattern == EGHBuildPattern::Volume) Intent.Layers = Tool.Alignment.LayerCount();
        if (Intent.Action == EGHBuildAction::Shorten)
        {
            Intent.LengthCm = Tool.Draft().LengthCm;
            Intent.bCutStart = Tool.Draft().bCutStart;
        }
    }
    const bool bPlacing = Intent.Action == EGHBuildAction::Place;
    if (Buildings.Outlines.Reuse(bPassivePreview && !Start && bPlacing,Pawn,Intent,
        Tool.Draft().Stroke.IsSet() || Tool.Draft().Anchor.IsSet(),
        Tool.Draft().Frozen ? Tool.Draft().Segment : INDEX_NONE))
    {
        BrushHint = Buildings.PreviewHint;
        return;
    }
    ON_SCOPE_EXIT { Buildings.PreviewHint = BrushHint; };
    Tool.ClearPreview();
    Buildings.HidePreview();
    FConstructionPlan Plan;
    FGHBuildRequest Actual;
    FText Hint;
    // 起按后 Twist 已是施工坐标系内的旋转，拖建和复核直接沿用。
    const auto* Heading = Tool.Draft().Stroke || Tool.Draft().Frozen ? nullptr : Tool.Alignment.Heading();
    auto Result = Pawn.Construction().PreviewStock(Intent,Plan,Actual,&Hint,nullptr,Heading);
    if (Tool.Draft().Stroke) Tool.Gesture.Observe(Actual.Drag,Plan.Drag);
    Tool.Alignment.ObserveGrip(Plan.Grip);
    const bool bSpan = Intent.Pattern == EGHBuildPattern::Span;
    if (!bSpan && Intent.bAutoStock && !Intent.LengthCm) Tool.SetLength(Actual.LengthCm);
    if (!bSpan) Focus.Update(Actual,Result);
    else if (Tool.Draft().Anchor && !Tool.Draft().Frozen)
    {
        Focus.Track({Intent.Drag.Eye,Intent.Drag.Aim,Plan.Snap.Get(Actual.Hit),Actual.SnapTargets.Y});
    }
    Result = Tool.CheckTarget(Actual, Result, State->Planet().Structures().Revision(), State->Planet().Revision());
    const bool bReady = Result == EPlacement::Ready;
    DrawStock(Intent, Actual, Plan, State->Planet().Structures().Pieces(), bReady);
    const bool bTrim = Actual.Action == EGHBuildAction::Shorten && !Plan.Updated.IsEmpty();
    const bool bRejected = !bReady && (Tool.Draft().Anchor || !Plan.Added.IsEmpty() ||
        !Plan.Updated.IsEmpty() || !Plan.Retired.IsEmpty());
    Buildings.Outlines.ReportPreview(bTrim || bRejected || !Plan.Skipped.IsEmpty(),
        bSpan ? TEXT("Span") : TEXT("Stock"),Result,Plan,
        Tool.Draft().Anchor && !Actual.Aim.IsNormalized() ? *Tool.Draft().Anchor : Actual,
        bTrim && bReady ? INVTEXT("截短前的轮廓，允许截短") : Hint);
    if (Start && Actual.Aim.IsNormalized() && (bReady || Result == EPlacement::Occupied)) *Start = Actual;
    if (!bReady)
    {
        // 拖建起点的占位提示不能覆盖整批的承重判定。
        if (Result == EPlacement::Overload)
        {
            BrushHint = BuildText::Reason(Result);
            return;
        }
        BrushHint = Hint.IsEmpty() ? BuildText::Reason(Result, Intent.Action) : Hint;
        if (Result == EPlacement::Shortage && bSpan)
        {
            // 混合库存可覆盖跨距时仅接收分段草稿。没有通过完整报价就不允许确认。
            if (Tool.Draft().Anchor && Actual.LengthCm > 0. && Actual.SegmentMaterials.Num() == Actual.SeamsCm.Num()+1)
            {
                if (Start) *Start = Actual;
                BrushHint = BuildText::Label(TEXT("当前材质不足 · 单击锁定终点，逐段换材"),
                    TEXT("Not enough of this material. Lock the end and change materials by segment."));
                return;
            }
            if (Tool.Draft().Frozen)
            {
                BrushHint = BuildText::Label(TEXT("缺料 · 点选红色分段后换材，或拖动接缝 · 补齐后才能确认"),
                    TEXT("Short of stock. Select a segment and change material or drag its seam to enable confirmation."));
                return;
            }
        }
        if (Tool.Draft().Anchor)
            BrushHint = FText::Format(BuildText::Label(TEXT("已选起点，点击另一根方材    ·    {0}"),
                TEXT("Pick the other piece    ·    {0}")),BrushHint);
        return;
    }
    Tool.Show(Actual, Plan.bRisk);
    DescribeStock(Actual, Plan, Tool.MeasureStock(Plan.Added));
}

void FConstructionTarget::DrawStock(const FGHBuildRequest& Intent, const FGHBuildRequest& Actual,
    const FConstructionPlan& Plan, const TArray<FPiece>& Parts, bool bReady)
{
    const bool bPlacing = Intent.Action == EGHBuildAction::Place;
    const bool bSpan = Intent.Pattern == EGHBuildPattern::Span;
    auto Color = bReady ? FLinearColor::White : FLinearColor::Red;
    if (!bPlacing)
        Color = !bReady ? FLinearColor(1.f,.18f,.08f) : Plan.bRisk ? FLinearColor(1.f,.68f,.12f) : FLinearColor(.15f,1.f,.57f);
    Buildings.Outlines.AddPieces(Plan.Skipped,FLinearColor::Red);
    if (Tool.Draft().Anchor)
    {
        Buildings.Outlines.MarkPoint(Tool.Draft().Anchor->Hit,Color);
        if (!bReady && Plan.Skipped.IsEmpty() && Plan.Added.IsEmpty())
        {
            FGHBuildRequest End;
            const auto Result = Pawn.Construction().PreviewSpanPoint(Intent.Drag.Eye,Intent.Drag.Aim,End,Intent.SnapTargets.Y);
            if (Result != EPlacement::Miss && Result != EPlacement::Pending)
                Buildings.Outlines.MarkRejectedSpan(Tool.Draft().Anchor->Hit,End.Hit);
        }
    }
    if (Actual.Action == EGHBuildAction::Shorten && !Plan.Updated.IsEmpty())
    {
        const auto& Kept = Plan.Updated[0];
        const auto Pose = Kept.Pose();
        const auto Tip = .5 * Module::SpanCm(Kept.Spec) * (Actual.bCutStart ? 1. : -1.);
        Buildings.Outlines.MarkPoint(Pose.TransformPosition(FVector(0.,0.,Tip)),FLinearColor::Yellow);
        const int32 Index = Algo::BinarySearchBy(Parts,Kept.Id,&FPiece::Id);
        if (Index != INDEX_NONE && Parts[Index].Active()) Buildings.Outlines.Add(Parts[Index],FLinearColor::Red);
        Buildings.Outlines.AddRetired(Plan.LostConnections,Parts,FLinearColor(1.f,.48f,.02f));
        Buildings.Outlines.AddPieces(Plan.Added,Color);
    }
    Buildings.Outlines.AddPieces(Plan.Updated,Color);
    Buildings.Outlines.AddRetired(Plan.Retired,Parts,Color);
    const bool bGuides = Settings.On(GH::Options::EId::Guides);
    const bool bSnap = bGuides && Plan.Snap.IsSet();
    if (bPlacing && !Plan.Added.IsEmpty())
    {
        const auto& First = Plan.Added[0];
        GH::Debug::ObservePlacement(*Pawn.GetWorld(),First.HostId,First.Pose().GetLocation());
        Buildings.Outlines.AddPlacement(Plan.Added,bReady,Tool.Draft().Frozen && bSpan ? Tool.Draft().Segment : INDEX_NONE);
        if (bSpan)
        {
            const auto& Last = Plan.Added.Last();
            if (!Tool.Draft().Anchor)
                Buildings.Outlines.MarkPoint(First.Pose().TransformPosition(FVector(0.,0.,-.5*Module::SpanCm(First.Spec))),Color);
            if (!bSnap)
                Buildings.Outlines.MarkPoint(Last.Pose().TransformPosition(FVector(0.,0.,.5*Module::SpanCm(Last.Spec))),Color);
        }
    }
    const auto& Shown = Plan.Added.IsEmpty() ? Plan.Skipped : Plan.Added;
    if (bPlacing && !Shown.IsEmpty())
        Buildings.Outlines.MarkSurface(Shown[0],Parts,Settings.On(GH::Options::EId::Grid),
            bGuides && !bSnap,Plan.Added.IsEmpty() ? FLinearColor::Red : Color);
    if (bPlacing && !bSpan && !Shown.IsEmpty() && Shown[0].FloorId)
    {
        const auto& Piece = Shown[0];
        Tool.Alignment.SetStock(Piece.Spec);
        Tool.Alignment.ObserveView(Piece.Pose().InverseTransformPosition(Pawn.GetActorLocation()));
    }
    if (bSnap) Buildings.Outlines.MarkSnap(*Plan.Snap,Camera);
    Buildings.ShowPreview(Buildings.Outlines,bPlacing);
}

void FConstructionTarget::DescribeStock(const FGHBuildRequest& Actual, const FConstructionPlan& Plan, double Length)
{
    FString Detail;
    if (Actual.IsRemoval())
    {
        Detail = BuildText::String(TEXT("拆除   ·   "),TEXT("Dismantle   ·   ")) + BuildText::Quote(Plan.Cost);
    }
    else if (Actual.Action == EGHBuildAction::Shorten)
        Detail = FText::Format(BuildText::Label(TEXT("黄点为保留端 · 剩 {0} cm · 失去 {1} 处连接 · 余料损耗"),
            TEXT("Keep yellow end · {0} cm · {1} connections lost · discard offcut")),Actual.LengthCm,Plan.LostConnections.Num()).ToString();
    else
    {
        Detail = FText::Format(BuildText::Label(TEXT("可放 {0} 根 · {1} cm"),
            TEXT("Ready {0} · {1} cm")),Plan.Added.Num(),Length).ToString();
        if (Plan.SkippedCount)
            Detail += FText::Format(BuildText::Label(TEXT(" · 跳过 {0}"),TEXT(" · skipped {0}")),Plan.SkippedCount).ToString();
        if (Plan.Shortage)
            Detail += FText::Format(BuildText::Label(TEXT(" · 缺料 {0}"),TEXT(" · short {0}")),Plan.Shortage).ToString();
        Detail += TEXT("   ") + BuildText::Quote(Plan.Cost,Length);
    }
    if (Plan.bRisk) Detail += BuildText::String(TEXT("   ⚠ 存在坍塌风险"),TEXT("   Collapse risk"));
    if (Tool.Draft().Frozen && Actual.Pattern == EGHBuildPattern::Span)
        Detail += BuildText::String(TEXT("   点段换材 · 拖动调缝"),TEXT("   Select segment · drag seam"));
    if (Tool.Draft().Frozen)
        Detail += FText::Format(BuildText::Label(TEXT("   {0} 确认 · Esc 取消"),TEXT("   {0} confirm · Esc cancel")),
            Settings.Label(EKeys::Enter)).ToString();
    else if (Actual.Pattern == EGHBuildPattern::Span)
        Detail += BuildText::String(TEXT("   单击锁定终点"),TEXT("   Click to lock end"));
    else if (Actual.IsRemoval() || Actual.Action == EGHBuildAction::Shorten)
        Detail += BuildText::String(TEXT("   单击选中后确认"),TEXT("   Click to select, then confirm"));
    BrushHint = FText::FromString(Detail);
}

bool FConstructionTarget::PickSpan(FVector Eye, FVector Direction)
{
    if (!Tool.Draft().Anchor)
    {
        FGHBuildRequest Point;
        if (Pawn.Construction().PreviewSpanPoint(Eye,Direction,Point,Focus.SnapTarget()) != EPlacement::Ready)
            return false;
        Tool.StartSpan(Point);
        Focus.Reset();
        return true;
    }
    const auto Shown = Tool.Shown();
    FGHBuildRequest Draft;
    AimPart(EGHBuildAction::Place, Eye, Direction, &Draft);
    if (!Tool.FreezeSpan(Shown, Draft)) return false;
    PreviewStock(*Tool.Draft().Frozen);
    return true;
}
