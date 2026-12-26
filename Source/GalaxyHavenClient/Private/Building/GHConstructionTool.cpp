#include "Building/GHConstructionTool.h"
#include "Building/GHBuildText.h"
#include "Debug/Inspect/GHDebugPlacement.h"
#include "Building/SGHBlueprintPanel.h"
#include "Planet/SGHPlanetView.h"
#include "Camera/CameraActor.h"
#include "GameFramework/PlayerController.h"
#include "Inventory/GHInventoryComponent.h"
#include "Engine/World.h"
#include "Misc/ScopeExit.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Planet/GHPlanetCharacter.h"

void GH::Building::FConstructionTool::MeasureTrim(const FPiece& Target, int32 Revision)
{
    if (TrimId == Target.Id && TrimRevision == Revision) return;
    TrimId = Target.Id;
    TrimRevision = Revision;
    // 每端至多 19 档。只在命中件或现场变化时用实际裁切规则查首个可用长度。
    const auto Longest = [&Target](bool bStart)
    {
        const double Current = Module::SpanCm(Target.Spec);
        for (double Cm = FMath::FloorToDouble((Current-.001)/Module::PitchCm)*Module::PitchCm; Cm > 0.; Cm -= Module::PitchCm)
        {
            auto Next = Target;
            if (Module::Shorten(Next,bStart,Cm)) return Cm;
        }
        return 0.;
    };
    bCutStart = false;
    MaxCm = Longest(false);
    OtherMaxCm = Longest(true);
    if (!MaxCm && OtherMaxCm) SwitchEnd();
}

void GH::Building::FConstructionTool::SwitchEnd()
{
    if (!OtherMaxCm) return;
    Swap(MaxCm,OtherMaxCm);
    bCutStart = !bCutStart;
    LengthCm = FMath::Min(LengthCm,MaxCm);
}

void SGHPlanetView::UpdateSection()
{
    const auto& Focus = Construction.Focus;
    if (UsingBuildView() && Construction.bSection && Focus && Camera.IsValid() && HasKeyboardFocus())
    {
        if (const auto* State = Walker->GetWorld()->GetGameState<AGHGalaxyGameState>())
            return Construction.Section.Update(*State,Focus->Point,Camera->GetActorLocation(),Focus->TargetId);
    }
    Construction.Section.Restore();
}

FReply SGHPlanetView::SampleConstruction()
{
    using namespace GH::Building;
    if (!Walker.IsValid() || StrokeStart || bPulling || PointerState.IsPressed() ||
        (BlueprintActive() && (!Blueprints->Quick() || Blueprints->Held()))) return FReply::Handled();
    FVector Eye, Aim;
    FHitResult Hit;
    auto* World = Walker->GetWorld();
    const auto* State = World->GetGameState<AGHGalaxyGameState>();
    const auto Area = Walker->GetBuildArea();
    if (!State || !State->IsBuildingReady() || !AimRay(AimPoint(), Eye, Aim) ||
        !World->LineTraceSingleByChannel(Hit, Eye, Eye + Area.TraceLengthCm() * Aim, ECC_Visibility,
            FCollisionQueryParams(SCENE_QUERY_STAT(BuildSample),true,Walker.Get()))) return FReply::Handled();
    const auto* Box = Cast<UGHBuildingBox>(Hit.GetComponent());
    if (!Box || !State->GetHomePieces().IsValidIndex(Box->PieceIndex)) return FReply::Handled();
    if (!Area.Contains(Hit.ImpactPoint)) return SelectUnavailable(BuildText::Reason(EPlacement::TooFar));
    const auto& Piece = State->GetHomePieces()[Box->PieceIndex];
    if (!Piece.Fixed() || !Piece.Owns(Box)) return FReply::Handled();
    if (Piece.Kind != EPart::Module) return FReply::Handled();
    if (!Piece.AssemblyPath.IsEmpty() && Blueprints) return Blueprints->SampleGroup(Piece);
    if (BlueprintActive()) Blueprints->Close();
    UnlockPlacement();
    FGHPartSpec Stock;
    Stock.Shape = Piece.Spec.Shape;
    Stock.Material = Piece.Spec.Material;
    Stock.Finish = Piece.Spec.Finish;
    auto Reply = UseEntry(GH::Pack::EEntry::Stock, false, Stock);
    Construction.ResetIntent();
    ClearBuildPreview();
    Placement.bManualRotation = true;
    Placement.Turns = (Piece.Rotation % 6) * 4 + Piece.Rotation / 6;
    Placement.Twist = Piece.Twist;
    Placement.FaceOffset = FIntPoint::ZeroValue;
    BrushHint = ActiveTool();
    return Reply;
}

void SGHPlanetView::AimPart(FVector Eye, FVector Aim, FGHBuildRequest* Start)
{
    using namespace GH::Building;
    FGHBuildRequest Request;
    Request.Action = ActionMode;
    Request.Eye = Eye;
    Request.Aim = Aim;
    if (ActionMode == EGHBuildAction::Shorten)
    {
        FPiece Target;
        FGHBuildRequest Hit;
        const auto Result = Walker->PreviewDismantle(Eye,Aim,Target,Hit);
        if (Result == EPlacement::TooFar && !Target.GroupId && Target.Kind == EPart::Module)
            return PreviewStock(Request,Start);
        if (Result != EPlacement::Ready || Target.GroupId || Target.Kind != EPart::Module)
        {
            BrushHint = BuildText::Label(TEXT("请选择单根已安装的方材"),TEXT("Choose a single installed piece"));
            return ClearBuildPreview();
        }
        Construction.MeasureTrim(Target,Hit.Revision);
        if (Construction.MaxCm < 20.)
        {
            BrushHint = BuildText::Label(TEXT("至少保留 20 cm"),TEXT("Keep at least 20 cm"));
            return ClearBuildPreview();
        }
        Request.LengthCm = Construction.MaxCm;
        Request.bCutStart = Construction.bCutStart;
    }
    else if (ActionMode == EGHBuildAction::Place)
    {
        Request.Spec = PartSpec;
        Request.bAutoStock = PartSpec.Shape == EGHShape::None;
        if (Request.bAutoStock)
        {
            const auto* Bag = Player->FindComponentByClass<UGHInventoryComponent>();
            if (Bag) Request.Spec.Shape = GH::Stock::Choose(Bag->GetSnapshot().Stock, PartSpec.Material,
                FMath::Max(20.,Construction.LengthCm));
            if (Request.Spec.Shape == EGHShape::None) Request.Spec.Shape = EGHShape::Cube;
            else if (!Construction.LengthCm && Placement.Pattern != EGHBuildPattern::Span)
                Construction.LengthCm = Module::StockCm(Request.Spec.Shape);
        }
        Request.Turns = Placement.Turns;
        Request.Twist = Placement.Twist;
        Request.bFreeAlign = Placement.Free();
        Request.FaceOffset = StrokeStart ? StrokeStart->FaceOffset : Placement.FaceOffset;
        if (Placement.Pattern == EGHBuildPattern::Span)
        {
            Request.Pattern = EGHBuildPattern::Span;
            if (!Construction.Anchor)
            {
                if (Construction.Outlines.Reuse(bPassivePreview && !Start,*Walker.Get(),Request,INDEX_NONE,false))
                {
                    BrushHint = Construction.PreviewHint;
                    return;
                }
                BuildPreview.Reset();
                Buildings.HidePreview();
                FGHBuildRequest Point;
                Module::FSnapGuide Snap;
                const auto Result = Walker->PreviewSpanPoint(Eye,Aim,Point,Placement.Free(),
                    Preferences->On(GH::Options::EId::Guides) ? &Snap : nullptr);
                const bool bValid = Result == EPlacement::Ready;
                BrushHint = bValid || Result == EPlacement::Miss ?
                    BuildText::Label(TEXT("单击第一个接点"),TEXT("Pick first connection")) : BuildText::Reason(Result);
                if (!Camera.IsValid() || Result == EPlacement::Miss) return ClearBuildPreview();
                Construction.Focus = FConstructionTool::FFocus{Eye,Aim,Point.Hit,Point.TargetId};
                Construction.PreviewHint = BrushHint;
                if (bValid && !Snap.Points.IsEmpty()) Construction.Outlines.MarkSnap(Snap,*Camera.Get());
                else Construction.Outlines.MarkPoint(Point.Hit,bValid ? FLinearColor::Green : FLinearColor::Red);
                Construction.Outlines.ReportPreview(!bValid,TEXT("SpanPoint"),Result,{},Point);
                return Construction.Outlines.Show(*Camera.Get(),true);
            }
            // 第一个接点已锁定。整段沿用选中它时的吸附模式，避免起点在复算时移动。
            Request.bFreeAlign = Construction.Anchor->bFreeAlign;
            Request.Eye = Construction.Anchor->Eye;
            Request.Aim = Construction.Anchor->Aim;
            Request.EndAim = DragEndAim(*Construction.Anchor,Eye,Aim);
            if (BuildPin == EBuildPin::None)
                Construction.Focus = FConstructionTool::FFocus{Eye,Aim,Construction.Anchor->Hit,Construction.Anchor->TargetId};
        }
        else
        {
            Request.LengthCm = Construction.LengthCm;
            Request.bManualRotation = Placement.bManualRotation;
        }
    }
    PreviewStock(Request, Start);
}

void SGHPlanetView::AimBatch(FVector Aim)
{
    FGHBuildRequest Intent = *StrokeStart;
    Intent.Pattern = Placement.Pattern;
    Intent.Layers = Intent.Pattern == EGHBuildPattern::Volume ? Placement.Layers : 1;
    Intent.EndAim = Aim;
    PreviewStock(Intent);
}

void SGHPlanetView::PreviewStock(const FGHBuildRequest& Input, FGHBuildRequest* Start)
{
    using namespace GH::Building;
    if (!Walker.IsValid() || !Camera.IsValid()) return ClearBuildPreview();
    const auto* State = Walker->GetWorld()->GetGameState<AGHGalaxyGameState>();
    if (!State) return ClearBuildPreview();
    auto Intent = Input;
    if (Construction.Frozen)
    {
        if (Intent.Pattern == EGHBuildPattern::Volume) Intent.Layers = Placement.Layers;
        if (Intent.Action == EGHBuildAction::Shorten)
        {
            Intent.LengthCm = Construction.LengthCm;
            Intent.bCutStart = Construction.bCutStart;
        }
    }
    const bool bPlacing = Intent.Action == EGHBuildAction::Place;
    if (Construction.Outlines.Reuse(bPassivePreview && !Start && bPlacing,*Walker.Get(),Intent,
        BuildRotation ? Placement.Axis : INDEX_NONE,StrokeStart.IsSet() || Construction.Anchor.IsSet(),
        Construction.Frozen ? Construction.Segment : INDEX_NONE))
    {
        BrushHint = Construction.PreviewHint;
        return;
    }
    ON_SCOPE_EXIT { Construction.PreviewHint = BrushHint; };
    BuildPreview.Reset();
    Placement.PreviewTwist.Reset();
    Buildings.HidePreview();
    FConstructionPlan Plan;
    FGHBuildRequest Actual;
    FText Hint;
    auto Result = Walker->PreviewStock(Intent,Plan,Actual,&Hint);
    if (Intent.Pattern != EGHBuildPattern::Span) UpdateBuildFocus(Actual,Result);
    const auto* Lock = StrokeStart ? &*StrokeStart : Construction.Frozen ? &*Construction.Frozen : nullptr;
    if (Lock && Result == EPlacement::Ready && (Lock->Revision != Actual.Revision ||
        Lock->TerrainRevision != Actual.TerrainRevision || Lock->InventoryRevision != Actual.InventoryRevision ||
        Lock->PlacementRevision != Actual.PlacementRevision || Lock->TargetId != Actual.TargetId))
        Result = EPlacement::Stale;
    if (Construction.Anchor && (Construction.Anchor->Revision != State->GetBuildRevision() ||
        Construction.Anchor->TerrainRevision != State->GetTerrainRevision()))
    {
        Construction.Anchor.Reset();
        Result = EPlacement::Stale;
    }
    const bool bReady = Result == EPlacement::Ready;
    Construction.bRisk = bReady && Plan.bRisk;
    auto Color = bReady ? FLinearColor::Green : FLinearColor::Red;
    if (!bPlacing)
        Color = !bReady ? FLinearColor(1.f,.18f,.08f) : Plan.bRisk ? FLinearColor(1.f,.68f,.12f) : FLinearColor(.15f,1.f,.57f);
    const auto& Parts = State->GetHomePieces();
    for (const auto& Part : Plan.Skipped) Construction.Outlines.Add(Part,FLinearColor::Red);
    if (Construction.Anchor)
    {
        Construction.Outlines.MarkPoint(Construction.Anchor->Hit,Color);
        if (!bReady && Plan.Skipped.IsEmpty() && Plan.Added.IsEmpty())
        {
            FGHBuildRequest End;
            if (Walker->PreviewSpanPoint(Intent.Eye,Intent.EndAim,End,Intent.bFreeAlign) != EPlacement::Miss)
                Construction.Outlines.MarkRejectedSpan(Construction.Anchor->Hit,End.Hit);
        }
    }
    int32 Lost = 0;
    const bool bTrim = Actual.Action == EGHBuildAction::Shorten && !Plan.Updated.IsEmpty();
    if (bTrim)
    {
        const auto& Kept = Plan.Updated[0];
        const auto Pose = Kept.Pose();
        const auto Tip = .5 * Module::SpanCm(Kept.Spec) * (Actual.bCutStart ? 1. : -1.);
        Construction.Outlines.MarkPoint(Pose.TransformPosition(FVector(0.,0.,Tip)),FLinearColor::Yellow);
        for (const auto& Old : Parts)
        {
            if (Old.Id == Kept.Id)
                Construction.Outlines.Add(Old,FLinearColor::Red);
            else if (Old.Fixed() && (Kept.ReferencesSupport(Old.Id) || Old.ReferencesSupport(Kept.Id)) &&
                !Module::Supports(Kept,Old) && !Module::Supports(Old,Kept))
            {
                ++Lost;
                Construction.Outlines.Add(Old,FLinearColor(1.f,.48f,.02f));
            }
        }
    }
    for (const auto& Part : Plan.Updated) Construction.Outlines.Add(Part,Color);
    for (int32 Index : Plan.Retired)
        if (Parts.IsValidIndex(Index)) Construction.Outlines.Add(Parts[Index],Color);
    const bool bGuides = Preferences->On(GH::Options::EId::Guides);
    const bool bSnap = bGuides && !Plan.Snap.Points.IsEmpty();
    if (!Plan.Added.IsEmpty())
    {
        const auto& First = Plan.Added[0];
        GH::Debug::ObservePlacement(*Walker->GetWorld(),First.HostId,First.Pose().GetLocation());
        for (int32 I=0; I<Plan.Added.Num(); ++I)
            Construction.Outlines.Add(Plan.Added[I],Color,Construction.Frozen &&
                Intent.Pattern == EGHBuildPattern::Span && I == Construction.Segment);
        if (Intent.Pattern == EGHBuildPattern::Span)
        {
            const auto& Last = Plan.Added.Last();
            if (!Construction.Anchor)
                Construction.Outlines.MarkPoint(First.Pose().TransformPosition(FVector(0.,0.,-.5*Module::SpanCm(First.Spec))),Color);
            if (!bSnap)
                Construction.Outlines.MarkPoint(Last.Pose().TransformPosition(FVector(0.,0.,.5*Module::SpanCm(Last.Spec))),Color);
        }
    }
    const auto& Shown = Plan.Added.IsEmpty() ? Plan.Skipped : Plan.Added;
    if (!Shown.IsEmpty() && (bPlacing || !Plan.Added.IsEmpty()))
        Construction.Outlines.MarkSurface(Shown[0],Parts,Preferences->On(GH::Options::EId::Grid),
            bGuides && !bSnap,Plan.Added.IsEmpty() ? FLinearColor::Red : Color);
    if (bPlacing && Intent.Pattern != EGHBuildPattern::Span && !Shown.IsEmpty() && Shown[0].FloorId)
    {
        Placement.PreviewTwist = Shown[0].Twist;
        if (BuildRotation)
        {
            const auto& Floor = Shown[0].Floor;
            const FVector Pivot = Plan.Snap.Points.IsEmpty() ? (Actual.TargetId ? Actual.Hit : Floor.GetLocation()) : Plan.Snap.Selected;
            Construction.Outlines.MarkAxes(Pivot, Floor.GetRotation(), Placement.Axis);
        }
    }
    if (bSnap) Construction.Outlines.MarkSnap(Plan.Snap,*Camera.Get());
    Construction.Outlines.Show(*Camera.Get(),bPlacing);
    const bool bRejected = !bReady && (Construction.Anchor || !Plan.Added.IsEmpty() ||
        !Plan.Updated.IsEmpty() || !Plan.Retired.IsEmpty());
    const bool bSpan = Intent.Pattern == EGHBuildPattern::Span;
    Construction.Outlines.ReportPreview(bTrim || bRejected || !Plan.Skipped.IsEmpty(),
        bSpan ? TEXT("Span") : TEXT("Stock"),Result,Plan,
        Construction.Anchor && !Actual.Aim.IsNormalized() ? *Construction.Anchor : Actual,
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
        BrushHint = Hint.IsEmpty() ? BuildText::Reason(Result) : Hint;
        if (Result == EPlacement::Shortage && Intent.Pattern == EGHBuildPattern::Span)
        {
            // 混合库存可覆盖跨距时仅接收分段草稿。没有通过完整报价就不写 BuildPreview。
            if (Construction.Anchor && Actual.LengthCm > 0. && Actual.SegmentMaterials.Num() == Actual.SeamsCm.Num()+1)
            {
                if (Start) *Start = Actual;
                BrushHint = BuildText::Label(TEXT("当前材质不足 · 单击锁定终点，逐段换材"),
                    TEXT("Not enough of this material. Lock the end and change materials by segment."));
                return;
            }
            if (Construction.Frozen)
            {
                BrushHint = BuildText::Label(TEXT("缺料 · 点选红色分段后换材，或拖动接缝 · 补齐后才能确认"),
                    TEXT("Short of stock. Select a segment and change material or drag its seam to enable confirmation."));
                return;
            }
        }
        if (Construction.Anchor)
            BrushHint = FText::Format(BuildText::Label(TEXT("已选起点，点击另一根方材    ·    {0}"),
                TEXT("Pick the other piece    ·    {0}")),BrushHint);
        return;
    }
    BuildPreview = Actual;
    FString Detail;
    if (Actual.IsRemoval())
    {
        Detail = BuildText::Label(TEXT("拆除   ·   "),TEXT("Dismantle   ·   ")).ToString() + SBlueprintPanel::CostText(Plan.Cost);
    }
    else if (Actual.Action == EGHBuildAction::Shorten)
        Detail = FText::Format(BuildText::Label(TEXT("黄点为保留端 · 剩 {0} cm · 失去 {1} 处连接 · 余料损耗"),
            TEXT("Keep yellow end · {0} cm · {1} connections lost · discard offcut")),Actual.LengthCm,Lost).ToString();
    else
    {
        double Length = 0.;
        const bool bMeasure = !Construction.Frozen && Actual.Pattern == EGHBuildPattern::Span;
        if (bMeasure)
        {
            Construction.Seams.Reset();
            Construction.Materials.Reset();
        }
        for (const auto& Part : Plan.Added)
        {
            if (bMeasure)
            {
                if (Length) Construction.Seams.Add(Length);
                Construction.Materials.Add(Part.Spec.Material);
            }
            Length += Module::SpanCm(Part.Spec);
        }
        if (bMeasure) Construction.SpanCm = Length;
        Detail = FText::Format(BuildText::Label(TEXT("可放 {0} 根 · {1} cm"),
            TEXT("Ready {0} · {1} cm")),Plan.Added.Num(),Length).ToString();
        if (Plan.SkippedCount)
            Detail += FText::Format(BuildText::Label(TEXT(" · 跳过 {0}"),TEXT(" · skipped {0}")),Plan.SkippedCount).ToString();
        if (Plan.Shortage)
            Detail += FText::Format(BuildText::Label(TEXT(" · 缺料 {0}"),TEXT(" · short {0}")),Plan.Shortage).ToString();
        Detail += TEXT("   ") + SBlueprintPanel::CostText(Plan.Cost);
        Detail += BuildText::Loss(Plan.Cost,Length);
    }
    if (Plan.bRisk) Detail += BuildText::Label(TEXT("   ⚠ 存在坍塌风险"),TEXT("   Collapse risk")).ToString();
    if (Construction.Frozen && Actual.Pattern == EGHBuildPattern::Span)
        Detail += BuildText::Label(TEXT("   点段换材 · 拖动调缝"),TEXT("   Select segment · drag seam")).ToString();
    if (Construction.Frozen)
        Detail += FText::Format(BuildText::Label(TEXT("   {0} 确认 · Esc 取消"),TEXT("   {0} confirm · Esc cancel")),
            Preferences->Label(EKeys::Enter)).ToString();
    else if (Actual.Pattern == EGHBuildPattern::Span)
        Detail += BuildText::Label(TEXT("   单击锁定终点"),TEXT("   Click to lock end")).ToString();
    else if (Actual.IsRemoval() || Actual.Action == EGHBuildAction::Shorten)
        Detail += BuildText::Label(TEXT("   单击选中后确认"),TEXT("   Click to select, then confirm")).ToString();
    BrushHint = FText::FromString(Detail);
}

FReply SGHPlanetView::PickSpan(FVector2D Point)
{
    FVector Eye,Aim;
    if (!PlacementRay(Point,Eye,Aim) || !Walker.IsValid()) return FReply::Handled();
    if (!Construction.Anchor)
    {
        FGHBuildRequest Anchor;
        if (Walker->PreviewSpanPoint(Eye,Aim,Anchor,Placement.Free()) == GH::Building::EPlacement::Ready)
        {
            Construction.Anchor = Anchor;
            UnlockPlacement();
        }
        return FReply::Handled();
    }
    const auto Shown = BuildPreview;
    FGHBuildRequest Draft;
    AimBuilding(Eye,Aim,Point,&Draft);
    if (!BuildPreview)
    {
        if (Draft.Pattern != EGHBuildPattern::Span || Draft.LengthCm <= 0. ||
            Draft.SegmentMaterials.Num() != Draft.SeamsCm.Num()+1) return FReply::Handled();
        Construction.SpanCm = Draft.LengthCm;
        Construction.Seams = Draft.SeamsCm;
        Construction.Materials = Draft.SegmentMaterials;
        Draft.LengthCm = 0.;
        Construction.Frozen = MoveTemp(Draft);
    }
    else
    {
        if (Shown && !GH::Building::FPlacementSequence::SamePlacement(*Shown,*BuildPreview)) return FReply::Handled();
        Construction.Frozen = *BuildPreview;
        Construction.Frozen->SeamsCm = Construction.Seams;
        Construction.Frozen->SegmentMaterials = Construction.Materials;
    }
    Construction.Segment = 0;
    RefreshSpanControls();
    Construction.Anchor.Reset();
    PreviewStock(*Construction.Frozen);
    return MouseLook(false);
}

FReply SGHPlanetView::ConfirmStock()
{
    if (!Construction.Frozen || !Walker.IsValid() || Placements.Pending()) return FReply::Handled();
    const auto Shown = BuildPreview;
    PreviewStock(*Construction.Frozen);
    if (Shown && BuildPreview && GH::Building::FPlacementSequence::SamePlacement(*Shown,*BuildPreview) &&
        SubmitPlacement(*BuildPreview))
    {
        Construction.ResetIntent();
        ClearBuildPreview();
    }
    return FReply::Handled().SetUserFocus(SharedThis(this));
}
