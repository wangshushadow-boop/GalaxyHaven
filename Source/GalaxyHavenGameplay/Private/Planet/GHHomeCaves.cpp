#include "Planet/GHHomeCaves.h"
#include <gametools/terrain/field.hpp>

namespace GH::Planet
{
    namespace Cavern = gametools::terrain;

    FVector FCaveSection::FloorAt(double T) const
    {
        const FVector Center = FMath::Lerp(A(), B(), T);
        return Center - Center.GetSafeNormal() * RadiusAt(T);
    }

    double FCaveSection::RoofDistance(FVector Ground) const
    {
        return FMath::PointDistToSegment(Ground, RoofA, RoofB) - RoofRadius;
    }

    bool FHomeCaves::Add(ECavePart Part, FVector A, FVector B, double RadiusA, double RadiusB, double PlanetRadius)
    {
        if (!(RadiusA > 0. && RadiusB > 0. && PlanetRadius > 0.)) return false;
        FCaveSection Section{Part, {ToPointM(A), ToPointM(B)}, RadiusA, RadiusB};
        const double Radius = FMath::Max(RadiusA, RadiusB);
        const auto Range = Cavern::brush_bounds(Section.Axis, {Radius, BrushBandM});
        if (!Range) return false;
        Section.Box = FromBoundsM(Range->min, Range->max);
        // 同样宽的深洞投影更宽。用轴线离星心的最小距离保守放大，并留出弦高余量。
        Section.RoofA = A.GetSafeNormal() * PlanetRadius;
        Section.RoofB = B.GetSafeNormal() * PlanetRadius;
        const double Inner = FMath::PointDistToSegment(FVector::ZeroVector, A, B) - Radius;
        if (Inner <= 0.) return false;
        const double Sag = PlanetRadius - ((Section.RoofA + Section.RoofB) * .5).Size();
        Section.RoofRadius = Radius * PlanetRadius / Inner + Sag;
        Section.RoofHeight = FMath::Max(A.Size() + RadiusA, B.Size() + RadiusB) + CoverM - PlanetRadius;
        Bounds += Section.Box;
        Parts.Add(Section);
        return true;
    }

    bool FHomeCaves::Intersects(const FBox& Block) const
    {
        return Bounds.Intersect(Block) && Parts.ContainsByPredicate(
            [&](const FCaveSection& Section) { return Section.Box.Intersect(Block); });
    }

    double FHomeCaves::Carve(FVector P, double Density) const
    {
        if (!Bounds.IsInsideOrOn(P)) return Density;
        const auto Point = ToPointM(P);
        for (const auto& Section : Parts)
        {
            if (!Section.Box.IsInsideOrOn(P)) continue;
            const auto Hit = Cavern::closest_on_path(Point, Section.Axis);
            Density = *Cavern::apply_brush(Density, Hit->distance, {Section.RadiusAt(Hit->t), BrushBandM},
                Cavern::Brush::Dig);
        }
        return Density;
    }

    bool FHomeCaves::IsMineWall(FVector P) const
    {
        // 包围盒会包含洞口附近的山坡。命中点还须贴近主洞或洞厅轮廓，留一格网格误差。
        for (const auto& Section : Parts)
        {
            if (Section.Part != ECavePart::Main && Section.Part != ECavePart::Chamber) continue;
            if (!Section.Box.IsInsideOrOn(P)) continue;
            const auto Hit = Cavern::closest_on_path(ToPointM(P), Section.Axis);
            if (FMath::Abs(Hit->distance - Section.RadiusAt(Hit->t)) <= 1.) return true;
        }
        return false;
    }

    bool FHomeCaves::CopperSeam(FVector P) const
    {
        // 任务铜矿贴主洞的同一侧。厚度不超过挖空时预留的插值带，可共用洞段包围盒。
        constexpr double ThicknessM = 1.5;
        static_assert(ThicknessM <= BrushBandM);
        if (!Bounds.IsInsideOrOn(P)) return false;
        for (const auto& Section : Parts)
        {
            if (Section.Part != ECavePart::Main || !Section.Box.IsInsideOrOn(P)) continue;
            const auto Hit = Cavern::closest_on_path(ToPointM(P), Section.Axis);
            const double Radius = Section.RadiusAt(Hit->t);
            const FVector Offset = P - FromPointM(Hit->closest);
            if (Hit->distance <= Radius + ThicknessM && Offset.Dot(Section.WallDirection()) >= .45 * Radius)
                return true;
        }
        return false;
    }
}
