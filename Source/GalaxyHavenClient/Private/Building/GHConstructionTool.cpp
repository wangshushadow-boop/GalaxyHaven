#include "Building/GHConstructionTool.h"
#include "Inventory/GHStock.h"
#include "Building/GHPlacementSequence.h"

using namespace GH::Building;

void FConstructionTool::Show(const FGHBuildRequest& Request, bool bCollapseRisk)
{
    Candidate = Request;
    bRisk = bCollapseRisk;
}

void FConstructionTool::ResetIntent(bool bKeepLength)
{
    const double Length = bKeepLength ? Edit.LengthCm : 0.;
    Edit = {};
    Edit.LengthCm = Length;
    TrimId = 0;
    TrimRevision = INDEX_NONE;
    Seams.Reset();
    Materials.Reset();
    ClearPreview();
}

bool FConstructionTool::CancelDraft()
{
    if (!Edit.Active()) return false;
    ResetIntent();
    return true;
}

void FConstructionTool::Select(TOptional<FGHPartSpec> Part, bool bKeepLength)
{
    ResetIntent(bKeepLength);
    Alignment = {};
    if (!Part) return;
    const double Full = Module::StockCm(Spec.Shape);
    Spec = *Part;
    if (Spec.Shape != EGHShape::None)
    {
        Edit.LengthCm = 0.;
        Alignment.SetStock(Spec);
    }
    else if (!Edit.LengthCm) Edit.LengthCm = Full;
}

void FConstructionTool::Sample(const FPiece& Piece)
{
    ResetIntent();
    Alignment.Sample(Piece);
}

void FConstructionTool::ChangePattern()
{
    if (Alignment.Mode() != EGHBuildPattern::Span) Edit.Anchor.Reset();
    ClearPreview();
}

double FConstructionTool::MaxLength() const
{
    if (Edit.Frozen && Edit.Frozen->Action == EGHBuildAction::Shorten) return Edit.MaxCm;
    return Spec.Shape == EGHShape::None ? Module::Catalog().Last().Size.Z : Module::StockCm(Spec.Shape);
}

void FConstructionTool::SetLength(double Cm)
{
    Edit.LengthCm = Cm;
    ClearPreview();
}

void FConstructionTool::AdjustLayers(int32 Step)
{
    if (!Edit.Frozen || Edit.Frozen->Pattern != EGHBuildPattern::Volume) return;
    Alignment.ChangeLayers(Step);
    ClearPreview();
}

void FConstructionTool::ClearPreview()
{
    Candidate.Reset();
}

void FConstructionTool::CheckArea(const GH::Interaction::FSiteArea& Area)
{
    if ((Edit.Anchor && !Area.Contains(Edit.Anchor->Hit)) || (Edit.Frozen && !Area.Contains(Edit.Frozen->Hit)))
        ResetIntent();
}

EStrokeResult FConstructionTool::Press(EGHBuildAction Action, FVector2D Point, TFunctionRef<void(FGHBuildRequest&)> Probe)
{
    // 重新取点允许已占用的起点参与批量铺设，但同一光标下不接受被替换的预览。
    const auto Shown = Candidate;
    const auto ShownAt = PreviewPoint;
    FGHBuildRequest Start;
    Probe(Start);
    if (!Start.Aim.IsNormalized() || (Shown && ShownAt.Equals(Point, 1.) &&
        !FPlacementSequence::SamePlacement(*Shown, Start))) return EStrokeResult::Ignore;
    if (Action == EGHBuildAction::Shorten || Action == EGHBuildAction::Dismantle)
    {
        if (!Candidate) return EStrokeResult::Ignore;
        Edit.LengthCm = Start.LengthCm;
        Edit.Frozen = MoveTemp(Start);
        return EStrokeResult::Freeze;
    }
    Gesture.Begin(Point,Start);
    Edit.Stroke = MoveTemp(Start);
    return EStrokeResult::Drag;
}

EStrokeResult FConstructionTool::Release(bool bCaptured, TFunctionRef<void()> Probe)
{
    // 松开时沿用原起点重算。不能把迟到的库存或他人抢占后的新位置当成玩家同意。
    const auto Shown = Candidate;
    if (bCaptured) Probe();
    Edit.Stroke.Reset();
    if (!bCaptured || !Candidate) return EStrokeResult::Ignore;
    if (!Shown || !FPlacementSequence::SamePlacement(*Shown, *Candidate)) return EStrokeResult::Stale;
    if (Candidate->Pattern != EGHBuildPattern::Volume) return EStrokeResult::Submit;
    Edit.Frozen = *Candidate;
    return EStrokeResult::Freeze;
}

bool FConstructionTool::Confirm(TFunctionRef<void(const FGHBuildRequest&)> Probe)
{
    if (!Edit.Frozen) return false;
    const auto Previous = Candidate;
    Probe(*Edit.Frozen);
    return Previous && Candidate && FPlacementSequence::SamePlacement(*Previous,*Candidate);
}

EPlacement FConstructionTool::CheckTarget(const FGHBuildRequest& Actual, EPlacement Result, int32 Revision, int32 TerrainRevision)
{
    if (Edit.Anchor && (Edit.Anchor->Revision != Revision || Edit.Anchor->TerrainRevision != TerrainRevision))
    {
        Edit.Anchor.Reset();
        return EPlacement::Stale;
    }
    const auto& Base = Edit.Stroke ? Edit.Stroke : Edit.Frozen;
    if (Base && Result == EPlacement::Ready && !FPlacementSequence::SameTarget(*Base,Actual)) return EPlacement::Stale;
    return Result;
}

FGHBuildRequest FConstructionTool::Batch() const
{
    FGHBuildRequest Intent = *Edit.Stroke;
    Intent.Pattern = Alignment.Mode();
    Intent.Layers = Intent.Pattern == EGHBuildPattern::Volume ? Alignment.LayerCount() : 1;
    Intent.Drag = Gesture.Ray;
    return Intent;
}

double FConstructionTool::MeasureStock(TConstArrayView<FPiece> Added)
{
    double Length = 0.;
    const bool bMeasure = !Edit.Frozen && Candidate && Candidate->Pattern == EGHBuildPattern::Span;
    if (bMeasure)
    {
        Seams.Reset();
        Materials.Reset();
    }
    for (const auto& Part : Added)
    {
        if (bMeasure)
        {
            if (Length) Seams.Add(Length);
            Materials.Add(Part.Spec.Material);
        }
        Length += Module::SpanCm(Part.Spec);
    }
    if (bMeasure) Edit.SpanCm = Length;
    return Length;
}

TInterval<double> FConstructionTool::SeamRange() const
{
    return Edit.HasSeam() ? GH::Stock::SeamRange(*Edit.Frozen, Edit.SpanCm, Edit.Segment) : TInterval<double>{};
}

void FConstructionTool::AdjustSeam(TOptional<float> Fraction)
{
    const auto Range = SeamRange();
    if (!Range.IsValid() || !Seams.IsValidIndex(Edit.Segment)) return;
    const double Position = Fraction ? Range.Interpolate(*Fraction) : Seams[Edit.Segment];
    GH::Stock::MoveSeam(Edit.Frozen->SeamsCm[Edit.Segment], Range, Position, Fraction.IsSet());
    ClearPreview();
}

void FConstructionTool::StartSpan(const FGHBuildRequest& Point)
{
    Edit.Anchor = Point;
    ClearPreview();
}

void FConstructionTool::SelectSegment(int32 Index)
{
    if (Edit.Frozen && Edit.Frozen->SegmentMaterials.IsValidIndex(Index)) Edit.Segment = Index;
}

void FConstructionTool::SetMaterial(uint8 Material)
{
    if (!Edit.HasSegment() || !GH::Stock::ValidMaterial(Material)) return;
    Edit.Frozen->SegmentMaterials[Edit.Segment] = Material;
    ClearPreview();
}

void FConstructionTool::UpdateJoints(int32 Count)
{
    JointCount = FMath::Max(1,Count);
    if (JointIndex >= JointCount) JointIndex = 0;
}

bool FConstructionTool::NextJoint()
{
    if (JointCount < 2) return false;
    JointIndex = (JointIndex + 1) % JointCount;
    ClearPreview();
    return true;
}

bool FConstructionTool::FreezeSpan(const TOptional<FGHBuildRequest>& Shown, FGHBuildRequest& Draft)
{
    if (!Edit.Anchor) return false;
    if (!Candidate)
    {
        if (Draft.Pattern != EGHBuildPattern::Span || Draft.LengthCm <= 0. ||
            Draft.SegmentMaterials.Num() != Draft.SeamsCm.Num()+1) return false;
        Edit.SpanCm = Draft.LengthCm;
        Seams = Draft.SeamsCm;
        Materials = Draft.SegmentMaterials;
        Draft.LengthCm = 0.;
        Edit.Frozen = MoveTemp(Draft);
    }
    else
    {
        if (Shown && !FPlacementSequence::SamePlacement(*Shown, *Candidate)) return false;
        Edit.Frozen = *Candidate;
        Edit.Frozen->SeamsCm = Seams;
        Edit.Frozen->SegmentMaterials = Materials;
    }
    Edit.Segment = 0;
    Edit.Anchor.Reset();
    return true;
}

void FBlockGun::Update(const FGHBuildReply& Reply, float DeltaSeconds)
{
    HitFlash = FMath::Max(0.f, HitFlash - DeltaSeconds);
    if (!PendingShot || Reply.Operation < PendingShot) return;
    if (Reply.Operation == PendingShot && Reply.Action == EGHBuildAction::Block &&
        Reply.Result == EPlacement::Ready && !Reply.bReplay) HitFlash = FlashSeconds;
    PendingShot = 0;
}

void FConstructionTool::MeasureTrim(const FPiece& Target, int32 Revision)
{
    if (TrimId == Target.Id && TrimRevision == Revision) return;
    TrimId = Target.Id;
    TrimRevision = Revision;
    // 每端至多 19 档。只在命中件或现场变化时用实际裁切规则查首个可用长度。
    const auto Longest = [&Target](bool bStart)
    {
        const double Current = Module::SpanCm(Target.Spec);
        for (double Cm = FMath::FloorToDouble((Current-Module::ContactToleranceCm)/Module::PitchCm)*Module::PitchCm; Cm > 0.; Cm -= Module::PitchCm)
        {
            auto Next = Target;
            if (Module::Shorten(Next,bStart,Cm)) return Cm;
        }
        return 0.;
    };
    Edit.bCutStart = false;
    Edit.MaxCm = Longest(false);
    Edit.OtherMaxCm = Longest(true);
    if (!Edit.MaxCm && Edit.OtherMaxCm) SwitchEnd();
}

void FConstructionTool::SwitchEnd()
{
    if (!Edit.OtherMaxCm) return;
    Swap(Edit.MaxCm,Edit.OtherMaxCm);
    Edit.bCutStart = !Edit.bCutStart;
    SetLength(FMath::Min(Edit.LengthCm,Edit.MaxCm));
}
