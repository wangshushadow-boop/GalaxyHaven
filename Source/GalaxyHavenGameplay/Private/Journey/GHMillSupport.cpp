#include "Journey/GHJourney.h"
#include "Building/GHStockSolid.h"

namespace
{
    bool Grounded(const GH::Building::FPiece& P)
    {
        return P.Fixed() && P.GroundModule() && P.Contacts && GH::Building::Module::ValidSpec(P.Spec);
    }

    using GH::Building::Module::Solid::FOutline;

    double FootprintArea(const FOutline& Face)
    {
        double Area = 0.;
        for (int32 I = 2; I < Face.Num(); ++I)
            Area += .5 * (Face[I-1]-Face[0]).Cross(Face[I]-Face[0]).Z;
        return Area;
    }

    // 仅从未覆盖区扣除顶面。逐边保留外侧，内侧继续裁剪，最后剩下的交集不再计入缺口。
    void SubtractTop(TArray<FOutline>& Gaps, const FOutline& Face)
    {
        using GH::Building::Module::Solid::Clip;
        for (int32 I = Gaps.Num()-1; I >= 0; --I)
        {
            const int32 Count = Gaps.Num();
            auto Inside = Gaps[I];
            auto Prev = Face.Last();
            for (const auto& Point : Face)
            {
                auto Normal = (Point-Prev).Cross(FVector::UpVector);
                Prev = Point;
                if (!Normal.Normalize()) continue;
                const double Limit = Normal.Dot(Point);
                auto Outside = Inside;
                Clip(Outside,-Normal,-Limit);
                if (FootprintArea(Outside) > UE_DOUBLE_SMALL_NUMBER) Gaps.Add(MoveTemp(Outside));
                Clip(Inside,Normal,Limit);
                if (Inside.Num() < 3) break;
            }
            if (FootprintArea(Inside) > UE_DOUBLE_SMALL_NUMBER)
                Gaps.RemoveAtSwap(I,1,EAllowShrinking::No);
            else
                Gaps.SetNum(Count,EAllowShrinking::No); // 无交集时保留原缺口，避免反复切碎。
        }
    }

    double Covered(const GH::Building::FPiece& Part, const FTransform& Mount, TArray<FOutline>& Gaps)
    {
        using namespace GH::Building::Module;
        const FTransform Local = Pose(Part).GetRelativeTransform(Mount);
        const FVector Half = AGHFieldStation::WorkExtent();
        const FBox Box = Solid::Bounds(Part.Spec).TransformBy(Local);
        if (Box.Min.X > Half.X || Box.Max.X < -Half.X || Box.Min.Y > Half.Y || Box.Max.Y < -Half.Y ||
            Box.Max.Z < -ContactToleranceCm || Box.Min.Z > ContactToleranceCm) return 0.;

        TArray<FVector> Vertices;
        TArray<int32> Indices;
        Mesh(Part,Vertices,Indices);
        for (auto& V : Vertices) V = Local.TransformPosition(V);
        double Area = 0.;
        for (int32 I = 0; I+2 < Indices.Num(); I+=3)
        {
            const auto A = Vertices[Indices[I]], B = Vertices[Indices[I+1]], C = Vertices[Indices[I+2]];
            if (FMath::Abs(A.Z) > ContactToleranceCm || FMath::Abs(B.Z) > ContactToleranceCm ||
                FMath::Abs(C.Z) > ContactToleranceCm || (B-A).Cross(C-A).Z <= 0.) continue;
            Solid::FOutline Face{A,B,C};
            Solid::Clip(Face, FVector::ForwardVector,Half.X);
            Solid::Clip(Face,-FVector::ForwardVector,Half.X);
            Solid::Clip(Face, FVector::RightVector,Half.Y);
            Solid::Clip(Face,-FVector::RightVector,Half.Y);
            const double Overlap = FootprintArea(Face);
            if (Overlap <= UE_DOUBLE_SMALL_NUMBER) continue;
            Area += Overlap;
            SubtractTop(Gaps,Face);
        }
        return Area;
    }
}

TOptional<FTransform> AGHFieldStation::MillPose(const GH::Building::FPiece& Base)
{
    using namespace GH::Building::Module;
    if (!Grounded(Base)) return {};
    const auto World = Pose(Base);
    const auto Up = Base.Floor.GetUnitAxis(EAxis::Z);
    const auto Axis = World.GetUnitAxis(EAxis::Z);
    const FVector Tangent = FMath::Abs(Axis.Dot(Up)) > .99 ? World.GetUnitAxis(EAxis::X) : Axis;
    for (const auto& Face : Solid::Cell(Base.Spec,Solid::Bounds(Base.Spec)))
    {
        if (!World.TransformVectorNoScale(Face.Normal).Equals(Up,1.e-6)) continue;
        FVector Center = FVector::ZeroVector;
        for (const FVector& V : Face.Loop) Center += V;
        Center = World.TransformPosition(Center / Face.Loop.Num());
        return FTransform(FRotationMatrix::MakeFromZX(Up,Tangent).ToQuat(),Center);
    }
    return {};
}

bool AGHFieldStation::MillSupport(const FTransform& Mount, TConstArrayView<GH::Building::FPiece> Parts,
    TArray<int32>& Supports)
{
    const FVector Half = WorkExtent();
    TArray<FOutline> Gaps;
    Gaps.Add(FOutline{FVector(-Half.X,-Half.Y,0.),FVector(Half.X,-Half.Y,0.),
        FVector(Half.X,Half.Y,0.),FVector(-Half.X,Half.Y,0.)});
    TArray<int32> Actual;
    for (const auto& P : Parts)
    {
        if (!Grounded(P) || !P.Floor.GetUnitAxis(EAxis::Z).Equals(Mount.GetUnitAxis(EAxis::Z),1.e-4)) continue;
        // 支撑名单记录所有接触安装面的方材，不受遍历顺序和其他方材遮盖影响。
        if (Covered(P,Mount,Gaps) > 1.e-6) Actual.Add(P.Id);
    }
    double Missing = 0.;
    for (const auto& Gap : Gaps) Missing += FootprintArea(Gap);
    if (Missing > .001) return false;
    Actual.Sort();
    Supports = MoveTemp(Actual);
    return true;
}
