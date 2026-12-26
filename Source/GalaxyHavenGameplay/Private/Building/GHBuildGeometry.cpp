#include "Building/GHBuildGeometry.h"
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

    TArray<FBoxPart> FPiece::CollisionBoxes() const
    {
        if (Kind != EPart::Module) return {};
        if (!Drill.Edited()) return Module::Boxes(*this);
        TArray<FBoxPart> Remainder;
        Remainder.Reserve(Drill.Boxes.Num());
        for (const auto& Box : Drill.Boxes) Remainder.Add(FBoxPart{Box.GetCenter(),Box.GetExtent()});
        return Remainder;
    }

    FVector FPiece::Extent() const
    {
        return Kind == EPart::Module ? Module::Extent(*this) : FVector::ZeroVector;
    }

    FTransform FPiece::Pose() const
    {
        return Module::Pose(*this);
    }

    bool Geometry::BlastHits(const FPiece& Part, FVector Center, double Radius)
    {
        const double Limit = Radius*Radius;
        if (!Part.Fixed() || Part.Kind != EPart::Module || !Module::ValidSpec(Part.Spec) ||
            Center.ContainsNaN() || Radius <= 0. || !FMath::IsFinite(Limit)) return false;
        const FVector Local = Part.Pose().InverseTransformPosition(Center);
        const auto Bounds = Module::Solid::Bounds(Part.Spec);
        if (Bounds.ComputeSquaredDistanceToPoint(Local) > Limit) return false;
        return Module::Solid::DistanceSquared(Part,Local) <= Limit;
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
        Next.Pending = Pieces;
        for (int32 I : Next.Changed) Next.Pending[I].bRemoved = true;
        Edit = MoveTemp(Next);
        return EPlacement::Ready;
    }
}
