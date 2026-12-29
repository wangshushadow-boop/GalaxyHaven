#pragma once

#include "Interaction/GHSite.h"
#include "Building/GHConstruction.h"
#include "Building/GHBuildGesture.h"

namespace GH::Building
{
    enum class EStrokeResult : uint8 { Ignore, Drag, Freeze, Submit, Stale };

    // 界面只读取本次草稿，切换工具时整体丢弃。可提交请求始终由现场复算生成。
    struct FConstructionDraft
    {
        TOptional<FGHBuildRequest> Stroke, Anchor, Frozen;
        double LengthCm = 0., MaxCm = 0., OtherMaxCm = 0.;
        bool bCutStart = false;
        int32 Segment = 0;
        double SpanCm = 0.;
        bool Active() const { return Stroke || Anchor || Frozen; }
        bool HasSegment() const { return Frozen && Frozen->SegmentMaterials.IsValidIndex(Segment); }
        bool HasSeam() const { return Frozen && Frozen->SeamsCm.IsValidIndex(Segment); }
    };

    class FConstructionTool
    {
    public:
        FBuildAlignment Alignment;
        FBuildGesture Gesture;
        const FGHPartSpec& Part() const { return Spec; }
        const FConstructionDraft& Draft() const { return Edit; }
        const TOptional<FGHBuildRequest>& Shown() const { return Candidate; }
        bool Risky() const { return Candidate && bRisk; }
        bool CanApplyAt(FVector2D Point) const { return Candidate && (Point-PreviewPoint).SizeSquared() <= 16; }
        void Show(const FGHBuildRequest& Request, bool bCollapseRisk = false);
        void ClearPreview();
        void RememberPreview(FVector2D Point) { if (Candidate) PreviewPoint = Point; }
        void CheckArea(const GH::Interaction::FSiteArea& Area);
        void Select(TOptional<FGHPartSpec> Part, bool bKeepLength);
        bool CancelDraft();
        TOptional<FVector2D> LastPoint;
        void Sample(const FPiece& Piece);
        void ResetIntent(bool bKeepLength = false);
        void CancelStroke() { Edit.Stroke.Reset(); }
        void ChangePattern();
        void SetLength(double Cm);
        void AdjustLayers(int32 Step);
        double MaxLength() const;

        EStrokeResult Press(EGHBuildAction Action, FVector2D Point, TFunctionRef<void(FGHBuildRequest&)> Probe);
        EStrokeResult Release(bool bCaptured, TFunctionRef<void()> Probe);
        bool Confirm(TFunctionRef<void(const FGHBuildRequest&)> Probe);
        FGHBuildRequest Batch() const;
        EPlacement CheckTarget(const FGHBuildRequest& Actual, EPlacement Result, int32 Revision, int32 TerrainRevision);

        void MeasureTrim(const FPiece& Target, int32 Revision);
        void SwitchEnd();
        void StartSpan(const FGHBuildRequest& Point);
        double MeasureStock(TConstArrayView<FPiece> Added);
        bool FreezeSpan(const TOptional<FGHBuildRequest>& Shown, FGHBuildRequest& Draft);
        TInterval<double> SeamRange() const;
        void AdjustSeam(TOptional<float> Fraction);
        void SelectSegment(int32 Index);
        void SetMaterial(uint8 Material);
        int32 SelectedJoint() const { return JointIndex; }
        int32 Joints() const { return JointCount; }
        void UpdateJoints(int32 Count);
        bool NextJoint();

    private:
        FGHPartSpec Spec;
        FConstructionDraft Edit;
        TOptional<FGHBuildRequest> Candidate;
        FVector2D PreviewPoint = FVector2D::ZeroVector;
        bool bRisk = false;
        int32 JointIndex = 0, JointCount = 1;
        int32 TrimId = 0, TrimRevision = INDEX_NONE;
        TArray<double> Seams;
        TArray<uint8> Materials;
    };

    class FBlockGun
    {
    public:
        bool Shell() const { return bShell; }
        void SwitchMode() { bShell = !bShell; }
        void Fired(int32 Operation) { PendingShot = Operation; }
        void Update(const FGHBuildReply& Reply, float DeltaSeconds);
        float Flash() const { return HitFlash / FlashSeconds; }
    private:
        static constexpr float FlashSeconds = .16f;
        bool bShell = false;
        int32 PendingShot = 0;
        float HitFlash = 0.f;
    };
}
