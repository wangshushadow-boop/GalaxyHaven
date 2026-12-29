#include "Facility/GHFieldStation.h"
#include "Building/GHStockSolid.h"
#include <gametools/math/polygon.hpp>
#include <vector>

namespace
{
    bool Grounded(const GH::Building::FPiece& P)
    {
        return P.Fixed() && P.GroundModule() && P.Contacts && GH::Building::Module::ValidSpec(P.Spec);
    }
}

TOptional<FTransform> AGHFieldStation::MillPose(const GH::Building::FPiece& Base)
{
    using namespace GH::Building::Module;
    if (!Grounded(Base)) return {};
    const auto World = Base.Pose();
    const auto Up = Base.Floor.GetUnitAxis(EAxis::Z);
    const auto Axis = World.GetUnitAxis(EAxis::Z);
    const FVector Tangent = FMath::Abs(Axis.Dot(Up)) > .99 ? World.GetUnitAxis(EAxis::X) : Axis;
    const auto Stock = Base.StockBounds();
    const auto Cell = Solid::Cell(Stock,Stock);
    if (Cell.Box.empty()) return {};
    for (const auto& Face : Cell.Box.faces())
    {
        if (!World.TransformVectorNoScale(Face.normal).Equals(Up,1.e-6)) continue;
        FVector Center = FVector::ZeroVector;
        for (const FVector& V : Face.loop) Center += V;
        Center = World.TransformPosition(Center / Face.loop.Num());
        return FTransform(FRotationMatrix::MakeFromZX(Up,Tangent).ToQuat(),Center);
    }
    return {};
}

bool AGHFieldStation::MillSupport(const FTransform& Mount, TConstArrayView<GH::Building::FPiece> Parts,
    TArray<int32>& Supports)
{
    using namespace GH::Building::Module;
    using namespace GH::Building::Module::Solid;
    auto Half = WorkExtent();
    Half.Z = 0.;
    const FBox Footprint(-Half,Half);
    const FBox Slab = Footprint.ExpandBy(FVector(0.,0.,ContactToleranceCm));
    std::vector<FOutline> Gaps;
    Gaps.push_back(gametools::math::axis_rectangle<FOutline>(Footprint.Min,Footprint.Max,2,0.,true));
    const auto Up = Mount.GetUnitAxis(EAxis::Z);
    TArray<int32> Actual, Indices;
    TArray<FVector> Vertices;
    for (const auto& P : Parts)
    {
        if (!Grounded(P) || !P.Floor.GetUnitAxis(EAxis::Z).Equals(Up,1.e-4)) continue;
        const auto Local = P.Pose().GetRelativeTransform(Mount);
        if (!Slab.Intersect(P.StockBounds().TransformBy(Local))) continue;

        Mesh(P,Vertices,Indices);
        for (auto& V : Vertices) V = Local.TransformPosition(V);
        double Area = 0.;
        for (int32 I = 0; I+2 < Indices.Num(); I+=3)
        {
            const auto& A = Vertices[Indices[I]], &B = Vertices[Indices[I+1]], &C = Vertices[Indices[I+2]];
            if (FMath::Abs(A.Z) > ContactToleranceCm || FMath::Abs(B.Z) > ContactToleranceCm ||
                FMath::Abs(C.Z) > ContactToleranceCm || (B-A).Cross(C-A).Z <= 0.) continue;
            FOutline Face{A,B,C};
            Clip(Face, FVector::ForwardVector,Half.X);
            Clip(Face,-FVector::ForwardVector,Half.X);
            Clip(Face, FVector::RightVector,Half.Y);
            Clip(Face,-FVector::RightVector,Half.Y);
            // 沿用 FVector::Normalize 的短边跳过规则。登记用裁片自身面积，重叠时仍计入。
            Area += gametools::math::subtract_convex(Gaps,Face,FVector::UpVector,
                Solid::Epsilon,UE_DOUBLE_SMALL_NUMBER,UE_SMALL_NUMBER,gametools::math::ShortEdges::Skip);
            if (Gaps.empty() && Area > 1.e-6) break;
        }
        // 即使没有缺口，仍须登记所有接触安装面的方材。
        if (Area > 1.e-6) Actual.Add(P.Id);
    }
    double Missing = 0.;
    for (const auto& Gap : Gaps) Missing += gametools::math::signed_area(Gap,FVector::UpVector);
    if (Missing > .001) return false;
    Actual.Sort();
    Supports = MoveTemp(Actual);
    return true;
}
