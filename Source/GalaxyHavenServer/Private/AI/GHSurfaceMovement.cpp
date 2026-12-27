#include "AI/GHSurfaceMovement.h"
#include "Planet/GHHomeScene.h"
#include "Planet/GHWildBeast.h"

namespace GH::AI
{
    TOptional<FSurfaceStep> ProbeStep(const FTraversalContext& Context, const AGHWildBeast& Beast,
        const FVector& Forward, double TravelCm, ESurfaceUse Use, TFunctionRef<bool(const FVector&)> IsClear)
    {
        if ((Use != ESurfaceUse::Walk && Use != ESurfaceUse::Push) || !IsValid(&Beast) ||
            Beast.GetWorld() != &Context.World) return {};
        const FVector Start = Beast.GetActorLocation();
        auto Trace = TraceSegment(Context, Start, Forward, TravelCm, Use);
        if (const auto* Failure = Trace.TryGet<FTraceFailure>())
        {
            if (Use != ESurfaceUse::Walk || Failure->Reason != ETraceFailure::StepHeight ||
                Failure->PrefixCm <= 0.) return {};
            // 从原起点重验一次，不累加行走高度，也不补走剩余距离。
            TravelCm = Failure->PrefixCm;
            Trace = TraceSegment(Context, Start, Forward, TravelCm, Use);
        }
        const auto* Segment = Trace.TryGet<FSurfaceSegment>();
        if (!Segment || !IsClear(Segment->EndCm)) return {};
        const FVector Facing = Use == ESurfaceUse::Push ? Beast.GetActorForwardVector() : Forward;
        return FSurfaceStep{Start, Segment->EndCm, Facing, TravelCm};
    }

    bool CommitStep(AGHWildBeast& Beast, const FSurfaceStep& Step)
    {
        if (!IsValid(&Beast) || !Beast.HasAuthority() || Beast.Health() <= 0 ||
            !Beast.GetActorLocation().Equals(Step.StartCm) || Step.EndCm.ContainsNaN() || Step.Facing.ContainsNaN())
            return false;
        const FVector Up = (Step.EndCm - GH::Planet::HomeCenter).GetSafeNormal();
        if (Up.IsZero()) return false;
        FVector Facing = FVector::VectorPlaneProject(Step.Facing, Up).GetSafeNormal();
        if (Facing.IsZero()) Facing = Beast.GetActorForwardVector();
        const FQuat Rotation = FRotationMatrix::MakeFromZX(Up, Facing).ToQuat();
        return Beast.SetActorLocationAndRotation(Step.EndCm, Rotation) &&
            IsValid(&Beast) && Beast.GetActorLocation().Equals(Step.EndCm);
    }
}
