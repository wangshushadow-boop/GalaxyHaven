#include "Building/GHBuildGeometry.h"
#include "Building/GHBuildingGrid.h"
#include "Building/GHModuleGround.h"
#include "Building/GHPartShape.h"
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

    bool Geometry::FindBlastTargets(const FBuildingGrid* Grid, TConstArrayView<FPiece> Parts,
        FVector Center, double Radius, TArray<int32>* Indices)
    {
        if (Indices) Indices->Reset();
        if (Center.ContainsNaN() || Radius <= 0. || !FMath::IsFinite(Radius*Radius)) return false;
        bool bHit = false;
        const auto Region = FBox::BuildAABB(Center,FVector(Radius+Module::ContactToleranceCm));
        FBuildingGrid::Visit(Grid,Parts,Region,[&](const FPiece& Part)
        {
            if ((bHit && !Indices) || !BlastHits(Part,Center,Radius)) return;
            bHit = true;
            if (Indices) Indices->Add(int32(&Part-Parts.GetData()));
        });
        return bHit;
    }

    EPlacement PlanBlast(const TArray<FPiece>& Pieces, FVector Center, double Radius, FStructureEdit& Edit,
        const FBuildingGrid* Grid)
    {
        if (Center.ContainsNaN() || Radius <= 0. || !FMath::IsFinite(Radius*Radius)) return EPlacement::Invalid;
        if (!Grid || Grid->Num() != Pieces.Num())
        {
            Grid = nullptr;
            TSet<int32> Ids;
            for (const auto& Part : Pieces)
            {
                if (Part.Id <= 0 || Ids.Contains(Part.Id) || Part.Kind != EPart::Module) return EPlacement::Invalid;
                Ids.Add(Part.Id);
                if (Part.Fixed() && (!Part.Floor.IsValid() || !Module::ValidSpec(Part.Spec))) return EPlacement::Invalid;
            }
        }
        TArray<int32> Indices;
        if (!Geometry::FindBlastTargets(Grid,Pieces,Center,Radius,&Indices)) return EPlacement::Miss;
        FStructureEdit Next;
        for (int32 I : Indices) Next.Add(I,Pieces[I]).bRemoved = true;
        Edit = MoveTemp(Next);
        return EPlacement::Ready;
    }
}
