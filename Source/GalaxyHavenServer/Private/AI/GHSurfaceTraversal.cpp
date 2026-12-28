#include "AI/GHSurfaceTraversal.h"
#include "AI/GHWildCost.h"
#include "CollisionQueryParams.h"
#include "Components/PrimitiveComponent.h"
#include "Engine/World.h"
#include "Planet/GHHomeScene.h"
#include "Planet/GHWildBeast.h"

namespace GH::AI
{
    using GH::Planet::HomeCenter;

    double StepRadius(double TravelCm, double ClearanceCm)
    {
        const double Samples = FMath::Max(1., FMath::CeilToDouble(TravelCm / MaxSampleInterval));
        const double Probe = FMath::Max(AGHWildBeast::BodyHeight, ClearanceCm + WildLookAhead);
        return TravelCm + Samples * MaxStepHeight + Probe;
    }

    bool Ground(UWorld& World, const FVector& Up, double Start, double End, FVector& Point, double MinUp)
    {
        if (!Up.IsNormalized() || !FMath::IsFinite(Start) || !FMath::IsFinite(End) ||
            Start <= End || End <= 0. || !FMath::IsFinite(MinUp)) return false;
        FHitResult Hit;
        if (!World.LineTraceSingleByObjectType(Hit, HomeCenter + Up * Start, HomeCenter + Up * End,
            FCollisionObjectQueryParams(ECC_WorldStatic), FCollisionQueryParams(SCENE_QUERY_STAT(WildGround), true)) ||
            !Hit.GetComponent() || !Hit.GetComponent()->ComponentHasTag(TEXT("HomeSurface")) ||
            Hit.ImpactNormal.Dot(Up) < MinUp) return false;
        Point = Hit.ImpactPoint + Up * AGHWildBeast::BodyHeight;
        return true;
    }

    TOptional<FVector> SurfaceDelta(const FVector& From, const FVector& TargetUp)
    {
        if (From.ContainsNaN() || !TargetUp.IsNormalized()) return {};
        const FVector Offset = From - HomeCenter;
        const double Radius = Offset.Size();
        if (!FMath::IsFinite(Radius) || Radius <= UE_DOUBLE_SMALL_NUMBER) return {};
        const double Cos = Offset.Dot(TargetUp) / Radius;
        if (Cos <= UE_DOUBLE_SMALL_NUMBER) return {};
        const FVector Delta = TargetUp * (Radius / Cos) - Offset;
        return Delta.IsNearlyZero(UE_DOUBLE_SMALL_NUMBER) ? FVector::ZeroVector : Delta;
    }

    const FCollisionResponseParams& FixedSurfaceResponses()
    {
        // 建筑使用 WorldDynamic。活动碎块、玩家和其它兽留到实际迈步时检查。
        static const FCollisionResponseParams Fixed = []
        {
            FCollisionResponseParams Params(ECR_Ignore);
            Params.CollisionResponse.SetResponse(ECC_WorldStatic, ECR_Block);
            Params.CollisionResponse.SetResponse(ECC_WorldDynamic, ECR_Block);
            return Params;
        }();
        return Fixed;
    }

    static bool SurfaceBlocked(const FTraversalContext& Context, const FVector& Start, const FVector& End, bool bPlan)
    {
        if (Context.Cost) ++Context.Cost->Sweeps;
        return Context.World.SweepTestByChannel(Start, End, FQuat::Identity, ECC_Pawn,
            FCollisionShape::MakeSphere(Context.ClearanceCm), FCollisionQueryParams(SCENE_QUERY_STAT(WildStep), true),
            bPlan ? FixedSurfaceResponses() : FCollisionResponseParams::DefaultResponseParam);
    }

    FTraceResult TraceSegment(const FTraversalContext& Context, const FVector& From, const FVector& Forward,
        double TravelCm, ESurfaceUse Use)
    {
        const auto Fail = [](ETraceFailure Reason, double PrefixCm = 0.)
        {
            return FTraceResult(TInPlaceType<FTraceFailure>{}, FTraceFailure{Reason, PrefixCm});
        };
        if ((Use != ESurfaceUse::Plan && Use != ESurfaceUse::Walk && Use != ESurfaceUse::Push) ||
            From.ContainsNaN() || Forward.ContainsNaN() || Context.HomeCm.ContainsNaN() ||
            !FMath::IsFinite(Context.LeashCm) || Context.LeashCm <= 0. ||
            !FMath::IsFinite(Context.ClearanceCm) || Context.ClearanceCm <= 0. ||
            !FMath::IsFinite(TravelCm) || TravelCm < 0. || TravelCm / MaxSampleInterval >= MAX_int32 ||
            (TravelCm == 0. && Use != ESurfaceUse::Walk)) return Fail(ETraceFailure::Invalid);

        const FVector Offset = From - HomeCenter;
        const double Radius = Offset.Size();
        const double StartFloor = Radius - AGHWildBeast::BodyHeight;
        if (!FMath::IsFinite(Radius) || StartFloor <= 0.) return Fail(ETraceFailure::Invalid);
        const FVector Direction = FVector::VectorPlaneProject(Forward, Offset / Radius).GetSafeNormal();
        if (Direction.IsZero()) return Fail(ETraceFailure::Invalid);

        const bool bPlan = Use == ESurfaceUse::Plan;
        const int32 Count = FMath::Max(1, FMath::CeilToInt32(TravelCm / MaxSampleInterval));
        FSurfaceSegment Segment{From, 0.};
        double Floor = StartFloor;
        double PrefixCm = 0.;
        for (int32 I = 0; I < Count; ++I)
        {
            const FVector Up = (Offset + Direction * (TravelCm * (I + 1) / Count)).GetSafeNormal();
            FVector Next;
            if (!Ground(Context.World, Up, Floor + MaxStepHeight, Floor - MaxStepHeight, Next))
                return Fail(ETraceFailure::NoSupport);
            const double NextFloor = FVector::Dist(Next, HomeCenter) - AGHWildBeast::BodyHeight;
            if (FMath::Abs(NextFloor - Floor) > MaxStepHeight + UE_KINDA_SMALL_NUMBER)
                return Fail(ETraceFailure::NoSupport);
            Floor = NextFloor;
            if (FVector::DistSquared(Next, Context.HomeCm) >
                FMath::Max(FMath::Square(Context.LeashCm), FVector::DistSquared(Segment.EndCm, Context.HomeCm)))
                return Fail(ETraceFailure::Leash);

            if (!bPlan && PrefixCm == 0. && FMath::Abs(Floor - StartFloor) > MaxStepHeight + UE_KINDA_SMALL_NUMBER)
            {
                if (Use != ESurfaceUse::Walk || I == 0) return Fail(ETraceFailure::StepHeight);
                // 继续检查后续支撑、领地与整步碰撞。只有单纯的累计高差超限才允许缩步。
                PrefixCm = TravelCm * I / Count;
            }

            // 规划逐段扫掠，实走检查整步。前探从落点沿当地切向出发，避免斜坡上漏检落点。
            if (bPlan || I == Count - 1)
            {
                const FVector& Start = bPlan ? Segment.EndCm : From;
                if (!Start.Equals(Next) && SurfaceBlocked(Context, Start, Next, bPlan))
                    return Fail(ETraceFailure::Blocked);
                if (Use != ESurfaceUse::Push)
                {
                    const FVector Ahead = FVector::VectorPlaneProject(Direction, Up).GetSafeNormal();
                    if (SurfaceBlocked(Context, Next, Next + Ahead * WildLookAhead, bPlan))
                        return Fail(ETraceFailure::Blocked);
                }
            }
            Segment.LengthCm += FVector::Dist(Segment.EndCm, Next);
            Segment.EndCm = Next;
        }
        if (PrefixCm > 0.) return Fail(ETraceFailure::StepHeight, PrefixCm);
        return FTraceResult(TInPlaceType<FSurfaceSegment>{}, Segment);
    }
}
