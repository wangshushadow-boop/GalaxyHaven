#include "Building/GHBuildGeometry.h"
#include "Building/GHBuildBaseline.h"
#include "Building/GHModuleGround.h"
#include "Building/GHStockSolid.h"

namespace GH::Building
{
    bool FPiece::Owns(const UGHBuildingBox* Box) const
    {
        return Box && Body.IsValid() && (Box == Body.Get() || Box->GetAttachParent() == Body.Get());
    }

    FVector FPiece::Footing(int32 Index) const
    {
        return Module::Footing(*this,Index);
    }

    FBox FPartGeometry::LocalBox(int32 Index) const
    {
        return Drill.Edited() ? Drill.Boxes[Index] : Module::Solid::Bounds(Spec);
    }

    double FPartGeometry::LocalDistanceSquared(const FVector& Point, bool bCollision) const
    {
        if (Point.ContainsNaN()) return DBL_MAX;
        double Best = DBL_MAX;
        for (int32 I = 0; I < BoxCount(); ++I)
        {
            auto Box = LocalBox(I);
            if (!Box.IsValid || Box.ContainsNaN() || Box.GetSize().GetMin() < 0.) continue;
            if (bCollision) Box = FBox::BuildAABB(Box.GetCenter(),Box.GetExtent());
            Best = FMath::Min(Best,Box.ComputeSquaredDistanceToPoint(Point));
            if (Best == 0.) break;
        }
        return Best;
    }

    FVector FPiece::Extent() const
    {
        return Kind == EPart::Module ? Module::Extent(*this) : FVector::ZeroVector;
    }

    FBox FPiece::WorldBounds() const
    {
        const FBox Local = Kind == EPart::Module ? Module::Solid::Bounds(Spec)
                                                 : FBox(FVector::ZeroVector,FVector::ZeroVector);
        return Local.TransformBy(Pose());
    }

    FTransform FPieceState::Pose() const
    {
        return {Floor.GetRotation()*Module::Orientation(*this),
                Floor.TransformPosition(FVector(LocalCm)+SubCm)};
    }

    bool Geometry::WithinDistanceSquared(const FPiece& Part, FVector Center, double Limit, bool bCollision)
    {
        const FVector Local = Part.Pose().InverseTransformPosition(Center);
        if (Part.Drill.Edited() && Module::Solid::Bounds(Part.Spec).ComputeSquaredDistanceToPoint(Local) > Limit)
            return false;
        return Part.BoxCount() && Part.LocalDistanceSquared(Local,bCollision) <= Limit;
    }

    bool Geometry::BlastHits(const FPiece& Part, FVector Center, double Radius)
    {
        const double Limit = Radius*Radius;
        if (!Part.Fixed() || Part.Kind != EPart::Module || !Module::ValidSpec(Part.Spec) ||
            Center.ContainsNaN() || Radius <= 0. || !FMath::IsFinite(Limit)) return false;
        return WithinDistanceSquared(Part,Center,Limit,false);
    }

    EPlacement PlanBlast(const TArray<FPiece>& Pieces, FVector Center, double Radius, FStructureEdit& Edit)
    {
        if (Center.ContainsNaN() || Radius <= 0. || !FMath::IsFinite(Radius*Radius)) return EPlacement::Invalid;
        TSet<int32> Ids;
        FStructureEdit Next;
        for (int32 I = 0; I < Pieces.Num(); ++I)
        {
            const auto& Part = Pieces[I];
            if (Part.Id <= 0 || Ids.Contains(Part.Id) || Part.Kind != EPart::Module) return EPlacement::Invalid;
            Ids.Add(Part.Id);
            if (!Part.Fixed()) continue;
            if (!Part.Floor.IsValid() || !Module::ValidSpec(Part.Spec)) return EPlacement::Invalid;
            if (Geometry::BlastHits(Part,Center,Radius)) Next.Changed.Add(I);
        }
        if (Next.Changed.IsEmpty()) return EPlacement::Miss;
#if WITH_DEV_AUTOMATION_TESTS
        Baseline::FStage CopyTime(&Baseline::FSample::Copy);
#endif
        Next.Pending = Pieces;
#if WITH_DEV_AUTOMATION_TESTS
        CopyTime.Stop(Next.Pending.Num());
#endif
        for (int32 I : Next.Changed) Next.Pending[I].bRemoved = true;
        Edit = MoveTemp(Next);
        return EPlacement::Ready;
    }
}
