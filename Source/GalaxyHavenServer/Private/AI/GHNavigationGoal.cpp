#include "AI/GHNavigationGoal.h"
#include "AI/GHSurfaceTraversal.h"
#include "AI/GHWildCost.h"
#include "Planet/GHPlanetCharacter.h"

namespace GH::AI
{
    constexpr double ProjectionSpanCm = 100.;

    double FSurfaceGoal::Range() const
    {
        return Type == EWildGoal::Home ? WildHomeRange : Type == EWildGoal::Bite ? BiteRangeCm : PointTolerance;
    }

    FBox FSurfaceGoal::ProjectionBounds(const FTraversalContext& Context) const
    {
        const FVector Up = Context.Coordinates.UpAt(CenterCm);
        const FVector Foot = CenterCm - Up * AGHWildBeast::BodyHeight;
        return FBox(ForceInit) + (Foot + Up * ProjectionSpanCm) + (Foot - Up * ProjectionSpanCm);
    }

    bool FSurfaceGoal::ProjectPoint(const FTraversalContext& Context)
    {
        if (Type != EWildGoal::Point) return false;
        const FVector Offset = CenterCm - Context.Coordinates.CenterCm;
        const double Floor = Offset.Size() - AGHWildBeast::BodyHeight;
        FVector Point;
        if (!Ground(Context.World, Context.Coordinates, Offset.GetSafeNormal(),
            Floor + ProjectionSpanCm, Floor - ProjectionSpanCm, Point) ||
            FVector::DistSquared(Point, Context.HomeCm) > FMath::Square(Context.LeashCm)) return false;
        CenterCm = Point;
        return true;
    }

    bool FSurfaceGoal::Reached(const FVector& Position, const AGHWildBeast& Beast, FWildCostStep* Cost) const
    {
        if (Type == EWildGoal::Point) return FVector::DistSquared(Position, CenterCm) <= FMath::Square(PointTolerance);
        if (Type == EWildGoal::Home) return AtHome(FVector::Dist(Position, CenterCm));
        const auto* Target = Beast.Target();
        return BiteRangeCm > 0. && FVector::DistSquared(Position, CenterCm) <= FMath::Square(BiteRangeCm) &&
            IsValid(Target) && Target->Actions().Life() == Beast.TargetLife() &&
            Beast.HasSightFrom(Position, *Target, BiteRangeCm, Cost ? &Cost->Sight : nullptr);
    }

    bool FSurfaceGoal::ForEachFinish(const FTraversalContext& Context, const FVector& From, double LimitCm,
        TFunctionRef<bool(const FVector&, double)> Visit) const
    {
        if (!FMath::IsFinite(LimitCm) || LimitCm <= 0.) return false;
        if (Type == EWildGoal::Point)
        {
            const auto Delta = Context.Coordinates.TangentDelta(From, CenterCm);
            if (!Delta) return false;
            const double Distance = Delta->Size();
            return Distance > UE_KINDA_SMALL_NUMBER && Distance <= LimitCm && Visit(*Delta / Distance, Distance);
        }

        // 图上的一段可以跨过多个合法高差，按整段可能达到的最大距离剔除远点。
        const double Rise = MaxStepHeight * FMath::CeilToDouble(LimitCm / MaxSampleInterval);
        const FVector Offset = CenterCm - From;
        if (Offset.SizeSquared() > FMath::Square(Range() + LimitCm + Rise)) return false;

        const FVector Radial = From - Context.Coordinates.CenterCm;
        const double Radius = Radial.Size();
        if (Radius <= UE_DOUBLE_SMALL_NUMBER) return false;
        const FVector Up = Radial / Radius;
        if (Up.Dot(CenterCm - Context.Coordinates.CenterCm) <= 0.) return false;
        const FVector Tangent = FVector::VectorPlaneProject(Offset, Up);
        FVector Forward = Tangent.GetSafeNormal(), Right;
        if (Forward.IsNearlyZero()) Up.FindBestAxisVectors(Forward, Right);
        else Right = FVector::CrossProduct(Up, Forward);

        // 坡面上最短的可达步可能朝侧后方。即使目标略偏离径向，也沿同一组八向查找。
        const double RangeSq = FMath::Square(Range() + UE_KINDA_SMALL_NUMBER);
        const double MaxScale = (Radius + Rise) / Radius;
        for (const FVector& Axis : {Forward, Forward + Right, Forward - Right, Right, -Right,
            Right - Forward, -Right - Forward, -Forward})
        {
            const FVector Direction = Axis.GetSafeNormal();
            const double Along = FMath::Max(0., Tangent.Dot(Direction));
            // 落点投到起点切面，最远为步长乘最大半径比。整段都碰不到目标范围时免探地。
            const auto TryLength = [&](double Travel)
            {
                const double Closest = FMath::Min(Along, Travel * MaxScale);
                return (Tangent - Direction * Closest).SizeSquared() <= RangeSq && Visit(Direction, Travel);
            };
            if (TryLength(LimitCm)) return true;
            for (double Travel = 5.; Travel < LimitCm; Travel += 5.)
                if (TryLength(Travel)) return true;
        }
        return false;
    }
}
