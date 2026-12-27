#include "Building/GHStockSolid.h"

namespace GH::Building::Module::Solid
{
    void Clip(FOutline& Loop, const FVector& Normal, double Max, FOutline* Outside)
    {
        gametools::math::clip_halfspace(Loop,Normal,Max,Epsilon,Outside);
    }

    int32 PrimarySide(FVector Normal)
    {
        int32 Axis = FMath::Abs(Normal.X) >= FMath::Abs(Normal.Y) ? 0 : 1;
        if (FMath::Abs(Normal.Z) > FMath::Abs(Normal[Axis])) Axis = 2;
        return Normal[Axis] > 0. ? Axis+1 : -Axis-1;
    }

    FVector FaceNormal(int32 Side)
    {
        FVector N = FVector::ZeroVector;
        if (Side != 0) N[FMath::Abs(Side)-1] = Side > 0 ? 1. : -1.;
        return N;
    }

    int32 FaceOf(FVector LocalNormal)
    {
        // 只有单位法线足够贴近某个轴时，才能吸附在对应的方材面上。
        return LocalNormal.GetAbsMax() > 1.-1.e-6 ? PrimarySide(LocalNormal) : 0;
    }

    static FBox StockOverlap(const FBox& Stock, const FBox& Region)
    {
        if (!Region.IsValid || Region.ContainsNaN() || Stock.ContainsNaN()) return FBox(ForceInit);
        const FBox Box = Stock.Overlap(Region);
        return Box.GetSize().GetMin() > Epsilon ? Box : FBox(ForceInit);
    }

    FCell Cell(const FGHPartSpec& Spec, const FBox& Region, const FTransform* Into)
    {
        const FBox Stock = Bounds(Spec);
        const FBox Box = StockOverlap(Stock,Region);
        FCell Result{FObb(Box.Min,Box.Max)};
        if (Result.Box.empty()) return Result;
        for (int32 Axis = 0; Axis < 3; ++Axis)
        {
            if (Box.Min[Axis]-Stock.Min[Axis] <= Epsilon) Result.Sides[2*Axis] = -(Axis+1);
            if (Stock.Max[Axis]-Box.Max[Axis] <= Epsilon) Result.Sides[2*Axis+1] = Axis+1;
        }
        if (Into)
            Result.Box.transform([&](const FVector& P){ return Into->TransformPosition(P); },
                [&](const FVector& N){ return Into->TransformVectorNoScale(N); });
        return Result;
    }

    bool Contains(const FPiece& Part, const FVector& Local)
    {
        if (!Bounds(Part.Spec).ExpandBy(ContactToleranceCm).IsInsideOrOn(Local)) return false;
        return !Part.Drill.Edited() || Part.Drill.Boxes.ContainsByPredicate([&](const FBox& Box)
        {
            return Box.ExpandBy(ContactToleranceCm).IsInsideOrOn(Local);
        });
    }

    bool Intersects(const FPiece& A, const FPiece& B)
    {
        const auto Relative = B.Pose().GetRelativeTransform(A.Pose());
        if (!Bounds(A.Spec).Intersect(Bounds(B.Spec).TransformBy(Relative))) return false;
        for (int32 I = 0; I < A.Drill.RegionCount(); ++I)
        {
            const auto X = Cell(A.Spec,A.LocalBox(I));
            if (X.Box.empty()) continue;
            for (int32 J = 0; J < B.Drill.RegionCount(); ++J)
            {
                const auto Y = Cell(B.Spec,B.LocalBox(J),&Relative);
                if (X.Box.penetrates(Y.Box,ContactToleranceCm,MinAxisSquared)) return true;
            }
        }
        return false;
    }

    bool RestrictDrill(FPartGeometry& Part)
    {
        const FBox Raw = Bounds(Part.Spec);
        double Volume = 0.;
        Part.Drill.Boxes.RemoveAll([&](FBox& Region)
        {
            Region = StockOverlap(Raw,Region);
            if (!Region.IsValid) return true;
            Volume += Region.GetVolume();
            return false;
        });
        const double Full = PitchCm*PitchCm*SpanCm(Part.Spec);
        if (Volume > Full+Epsilon) return false;
        if (Part.Drill.Boxes.IsEmpty()) Part.Drill.Remaining = 0.f;
        else if (Volume >= Full-Epsilon) Part.Drill = {};
        else Part.Drill.Remaining = FMath::Min(.99999994f,float(Volume/Full));
        return Part.Drill.Valid();
    }
}

namespace GH::Building::Module
{
    double VolumeCm3(const FPartGeometry& Part)
    {
        if (!Part.Drill.Edited()) return PitchCm*PitchCm*SpanCm(Part.Spec);
        double Volume = 0.;
        for (const auto& Box : Part.Drill.Boxes) Volume += Box.GetVolume();
        return Volume;
    }

    FVector Centroid(const FPiece& Part)
    {
        if (!Part.Drill.Edited()) return FVector::ZeroVector;
        FVector Total = FVector::ZeroVector;
        double Volume = 0.;
        for (const auto& Box : Part.Drill.Boxes)
        {
            const double Amount = Box.GetVolume();
            Volume += Amount;
            Total += Box.GetCenter()*Amount;
        }
        return Volume > 0. ? Total/Volume : FVector::ZeroVector;
    }

    void Mesh(const FPartGeometry& Part, TArray<FVector>& Vertices, TArray<int32>& Indices)
    {
        Vertices.Reset();
        Indices.Reset();
        for (int32 Region = 0; Region < Part.Drill.RegionCount(); ++Region)
        {
            const int32 Base = Vertices.Num();
            const auto Cell = Solid::Cell(Part.Spec,Part.LocalBox(Region));
            for (const auto& Face : Cell.Box.faces())
            {
                int32 First = INDEX_NONE, Previous = INDEX_NONE;
                for (const auto& Vertex : Face.loop)
                {
                    int32 I = Base;
                    while (I < Vertices.Num() && !Vertices[I].Equals(Vertex,1.e-7)) ++I;
                    if (I == Vertices.Num()) Vertices.Add(Vertex);
                    if (First == INDEX_NONE) First = I;
                    else if (Previous != First) Indices.Append({First,Previous,I});
                    Previous = I;
                }
            }
        }
    }
}
