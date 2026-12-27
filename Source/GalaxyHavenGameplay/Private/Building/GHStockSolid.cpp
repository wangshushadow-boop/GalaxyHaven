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

    FCell Cell(const FBox& Stock, const FBox& Region, const FTransform* Into)
    {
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

    bool Intersects(const FPiece& A, const FPiece& B)
    {
        const auto Relative = B.Pose().GetRelativeTransform(A.Pose());
        FBox FullA, FullB;
        const auto Left = A.Regions(FullA), Right = B.Regions(FullB);
        if (!FullA.Intersect(FullB.TransformBy(Relative))) return false;
        for (const auto& BoxA : Left)
        {
            const auto X = Cell(FullA,BoxA);
            if (X.Box.empty()) continue;
            for (const auto& BoxB : Right)
            {
                const auto Y = Cell(FullB,BoxB,&Relative);
                if (X.Box.penetrates(Y.Box,ContactToleranceCm,MinAxisSquared)) return true;
            }
        }
        return false;
    }

    bool RestrictDrill(FPartGeometry& Part)
    {
        const FBox Raw = Part.StockBounds();
        double Volume = 0.;
        Part.Drill.Boxes.RemoveAll([&](FBox& Region)
        {
            Region = StockOverlap(Raw,Region);
            if (!Region.IsValid) return true;
            Volume += Region.GetVolume();
            return false;
        });
        const double Full = Raw.GetVolume();
        if (Volume > Full+Epsilon) return false;
        if (Part.Drill.Boxes.IsEmpty()) Part.Drill.Remaining = 0.f;
        else if (Volume >= Full-Epsilon) Part.Drill = {};
        else Part.Drill.Remaining = FMath::Min(.99999994f,float(Volume/Full));
        return Part.Drill.Valid();
    }
}

namespace GH::Building::Module
{
    void Mesh(const FPartGeometry& Part, TArray<FVector>& Vertices, TArray<int32>& Indices)
    {
        Vertices.Reset();
        Indices.Reset();
        FBox Stock;
        for (const auto& Region : Part.Regions(Stock))
        {
            const int32 Base = Vertices.Num();
            const auto Cell = Solid::Cell(Stock,Region);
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
