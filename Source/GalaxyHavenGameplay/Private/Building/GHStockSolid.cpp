#include "Building/GHStockSolid.h"

namespace GH::Building::Module::Solid
{
    static constexpr double Epsilon = 1.e-8;

    void Clip(FOutline& Loop, const FVector& Normal, double Max)
    {
        if (Loop.IsEmpty()) return;
        FOutline Result;
        FVector A = Loop.Last();
        double DA = A.Dot(Normal)-Max;
        for (const FVector& B : Loop)
        {
            const double DB = B.Dot(Normal)-Max;
            if ((DA < -Epsilon && DB > Epsilon) || (DA > Epsilon && DB < -Epsilon))
                Result.Add(A+(B-A)*(DA/(DA-DB)));
            if (DB <= Epsilon) Result.Add(B);
            A = B;
            DA = DB;
        }
        Loop = MoveTemp(Result);
    }

    int32 PrimarySide(FVector Normal)
    {
        int32 Axis = FMath::Abs(Normal.X) >= FMath::Abs(Normal.Y) ? 0 : 1;
        if (FMath::Abs(Normal.Z) > FMath::Abs(Normal[Axis])) Axis = 2;
        return Normal[Axis] > 0. ? Axis+1 : -Axis-1;
    }

    FVector FaceNormal(const FGHPartSpec&, int32 Side)
    {
        FVector N = FVector::ZeroVector;
        if (Side != 0) N[FMath::Abs(Side)-1] = Side > 0 ? 1. : -1.;
        return N;
    }

    int32 FaceOf(const FGHPartSpec& Spec, FVector LocalNormal)
    {
        int32 Face = 0;
        double Best = 1.-1.e-6;
        for (int32 Side : {-3,-2,-1,1,2,3})
        {
            const double Dot = FaceNormal(Spec,Side).Dot(LocalNormal);
            if (Dot > Best)
            {
                Best = Dot;
                Face = Side;
            }
        }
        return Face;
    }

    FOutline Rectangle(const FBox& Region, int32 Side)
    {
        const int32 Axis = FMath::Abs(Side)-1;
        const int32 U = (Axis+1)%3, V = (Axis+2)%3;
        FVector Low = Region.Min;
        Low[Axis] = Side > 0 ? Region.Max[Axis] : Region.Min[Axis];
        auto A = Low, B = Low, C = Low;
        A[U] = B[U] = Region.Max[U];
        C[V] = B[V] = Region.Max[V];
        if (Side < 0) Swap(A,C);
        return {Low,A,B,C};
    }

    FCell Cell(const FGHPartSpec& Spec, const FBox& Region)
    {
        FCell Faces;
        const FBox Stock = Bounds(Spec);
        const FBox Box = Stock.Overlap(Region);
        if (!Box.IsValid || Box.GetSize().GetMin() <= Epsilon) return Faces;
        for (int32 Side : {-1,1,-2,2,-3,3})
        {
            const int32 Axis = FMath::Abs(Side)-1;
            const double Gap = Side < 0 ? Box.Min[Axis]-Stock.Min[Axis] : Stock.Max[Axis]-Box.Max[Axis];
            Faces.Add(FFace{FaceNormal(Spec,Side),Rectangle(Box,Side),Gap <= Epsilon ? Side : 0});
        }
        return Faces;
    }

    void Transform(FCell& Faces, const FTransform& Pose)
    {
        for (auto& Face : Faces)
        {
            Face.Normal = Pose.TransformVectorNoScale(Face.Normal);
            for (auto& Vertex : Face.Loop) Vertex = Pose.TransformPosition(Vertex);
        }
    }

    bool Contains(const FPiece& Part, const FVector& Local)
    {
        if (!Bounds(Part.Spec).ExpandBy(ContactToleranceCm).IsInsideOrOn(Local)) return false;
        return !Part.Drill.Edited() || Part.Drill.Boxes.ContainsByPredicate([&](const FBox& Box)
        {
            return Box.ExpandBy(ContactToleranceCm).IsInsideOrOn(Local);
        });
    }

    // 盒只有三条独立的边方向。先查六条面法线，再查九条边叉积。
    bool CellOverlap(const FCell& A, const FCell& B)
    {
        if (A.IsEmpty() || B.IsEmpty()) return false;
        const auto Separates = [&](FVector Axis)
        {
            if (!Axis.Normalize(1.e-16)) return false;
            const auto Project = [&](const FCell& Box)
            {
                // 首对相对面恰好包含盒的八个顶点。
                FVector2D Range(DBL_MAX,-DBL_MAX);
                for (int32 I = 0; I < 2; ++I)
                for (const auto& P : Box[I].Loop)
                {
                    const double D = Axis.Dot(P);
                    Range.X = FMath::Min(Range.X,D);
                    Range.Y = FMath::Max(Range.Y,D);
                }
                return Range;
            };
            const auto X = Project(A), Y = Project(B);
            return X.Y <= Y.X + ContactToleranceCm || Y.Y <= X.X + ContactToleranceCm;
        };
        for (int32 I : {0,2,4})
            if (Separates(A[I].Normal) || Separates(B[I].Normal)) return false;
        for (int32 I : {0,2,4})
        for (int32 J : {0,2,4})
            if (Separates(A[I].Normal.Cross(B[J].Normal))) return false;
        return true;
    }

    template<class Visitor>
    static bool Visit(const FPiece& Part, Visitor Fn)
    {
        if (!Part.Drill.Edited()) return Fn(Cell(Part.Spec,Bounds(Part.Spec)));
        for (const auto& Region : Part.Drill.Boxes)
            if (Fn(Cell(Part.Spec,Region))) return true;
        return false;
    }

    double DistanceSquared(const FPiece& Part, const FVector& Local)
    {
        if (!Part.Drill.Edited()) return Bounds(Part.Spec).ComputeSquaredDistanceToPoint(Local);
        double Best = DBL_MAX;
        for (const auto& Box : Part.Drill.Boxes)
            Best = FMath::Min(Best,Box.ComputeSquaredDistanceToPoint(Local));
        return Best;
    }

    bool Intersects(const FPiece& A, const FPiece& B)
    {
        const auto Relative = Pose(B).GetRelativeTransform(Pose(A));
        if (!Bounds(A.Spec).Intersect(Bounds(B.Spec).TransformBy(Relative))) return false;
        return Visit(A,[&](const FCell& X)
        {
            return Visit(B,[&](FCell&& Y)
            {
                Transform(Y,Relative);
                return CellOverlap(X,Y);
            });
        });
    }

    bool RestrictDrill(FPiece& Part)
    {
        const FBox Raw = Bounds(Part.Spec);
        double Volume = 0.;
        Part.Drill.Boxes.RemoveAll([&](FBox& Region)
        {
            Region = Region.Overlap(Raw);
            if (!Region.IsValid || Region.GetSize().GetMin() <= Epsilon) return true;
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
    double VolumeCm3(const FPiece& Part)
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

    void Hulls(const FPiece& Part, TArray<TArray<FVector>>& Out)
    {
        Out.Reset();
        Solid::Visit(Part,[&](const Solid::FCell& Cell)
        {
            if (Cell.IsEmpty()) return false;
            auto& Hull = Out.AddDefaulted_GetRef();
            for (const auto& Face : Cell)
            for (const auto& Vertex : Face.Loop)
                if (!Hull.ContainsByPredicate([&](const FVector& P){ return Vertex.Equals(P,1.e-7); }))
                    Hull.Add(Vertex);
            return false;
        });
    }

    void Mesh(const FPiece& Part, TArray<FVector>& Vertices, TArray<int32>& Indices)
    {
        Vertices.Reset();
        Indices.Reset();
        Solid::Visit(Part,[&](const Solid::FCell& Cell)
        {
            const int32 Base = Vertices.Num();
            for (const auto& Face : Cell)
            {
                int32 First = INDEX_NONE, Previous = INDEX_NONE;
                for (const auto& Vertex : Face.Loop)
                {
                    int32 I = Base;
                    while (I < Vertices.Num() && !Vertices[I].Equals(Vertex,1.e-7)) ++I;
                    if (I == Vertices.Num()) Vertices.Add(Vertex);
                    if (First == INDEX_NONE) First = I;
                    else if (Previous != First) Indices.Append({First,Previous,I});
                    Previous = I;
                }
            }
            return false;
        });
    }
}
