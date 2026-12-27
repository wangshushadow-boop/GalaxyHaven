#include "Building/GHBuildGeometry.h"
#include "Building/GHBuildingGrid.h"
#include "Building/GHPartShape.h"
#include "Building/GHStockSolid.h"
#include "GameToolsSpace.h"
#include <span>

namespace GH::Building
{
    bool FPiece::Owns(const UGHBuildingBox* Box) const
    {
        return Box && Body.IsValid() && (Box == Body.Get() || Box->GetAttachParent() == Body.Get());
    }

    FBox FPartGeometry::StockBounds() const
    {
        const FVector Half(Module::HalfWidth,Module::HalfWidth,Module::SpanCm(Spec)*.5);
        return FBox(-Half,Half);
    }

    FVector FPartGeometry::Extent() const
    {
        return Kind == EPart::Module ? StockBounds().GetExtent() : FVector::ZeroVector;
    }

    TConstArrayView<FBox> FPartGeometry::Regions(FBox& Stock, bool bUndrilled) const
    {
        Stock = StockBounds();
        if (!bUndrilled && Drill.Edited()) return Drill.Boxes;
        return {&Stock,1};
    }

    FBox FPartGeometry::LocalBox(int32 Index) const
    {
        return Drill.Edited() ? Drill.Boxes[Index] : StockBounds();
    }

    bool FPartGeometry::ContainsLocal(const FVector& Point) const
    {
        if (!StockBounds().ExpandBy(Module::ContactToleranceCm).IsInsideOrOn(Point)) return false;
        return !Drill.Edited() || Drill.Boxes.ContainsByPredicate([&](const FBox& Box)
        {
            return Box.ExpandBy(Module::ContactToleranceCm).IsInsideOrOn(Point);
        });
    }

    double FPartGeometry::LocalDistanceSquared(const FVector& Point, bool bCollision) const
    {
        if (Point.ContainsNaN()) return DBL_MAX;
        double Best = DBL_MAX;
        for (int32 I = 0; I < BoxCount(); ++I)
        {
            auto Box = LocalBox(I);
            if (!Box.IsValid || Box.ContainsNaN() || Box.GetSize().GetMin() < 0.) continue;
            if (bCollision) Box = Geometry::CollisionBounds(Box);
            Best = FMath::Min(Best,Box.ComputeSquaredDistanceToPoint(Point));
            if (Best == 0.) break;
        }
        return Best;
    }

    double FPartGeometry::VolumeCm3() const
    {
        if (!Drill.Edited()) return StockBounds().GetVolume();
        double Volume = 0.;
        for (const FBox& Box : Drill.Boxes) Volume += Box.GetVolume();
        return Volume;
    }

    FVector FPartGeometry::LocalCentroid() const
    {
        if (!Drill.Edited()) return FVector::ZeroVector;
        FVector Total = FVector::ZeroVector;
        double Volume = 0.;
        for (const FBox& Box : Drill.Boxes)
        {
            const double Amount = Box.GetVolume();
            Volume += Amount;
            Total += Box.GetCenter()*Amount;
        }
        return Volume > 0. ? Total/Volume : FVector::ZeroVector;
    }

    bool FPartGeometry::ValidGeometry() const
    {
        if (!Module::ValidSpec(Spec) || !Drill.Valid()) return false;
        if (!Drill.Edited()) return true;
        const FBox Stock = StockBounds();
        const FBox Bounds = Stock.ExpandBy(Module::ContactToleranceCm);
        for (int32 I = 0; I < Drill.Boxes.Num(); ++I)
        {
            const auto& Box = Drill.Boxes[I];
            if (!Bounds.IsInsideOrOn(Box)) return false;
            for (int32 J = 0; J < I; ++J)
                if (Box.Overlap(Drill.Boxes[J]).GetSize().GetMin() > UE_DOUBLE_SMALL_NUMBER) return false;
        }
        return FMath::IsNearlyEqual(VolumeCm3()/Stock.GetVolume(),double(RemainingFraction()),1.e-6);
    }

    bool FPartGeometry::Connected() const
    {
        if (!Drill.Edited()) return true;
        if (Drill.Boxes.IsEmpty()) return false;
        // 分区会重排输入，不能改动接地采样和同步使用的余盒顺序。
        TArray<Aabb,TInlineAllocator<16>> Boxes;
        Boxes.Reserve(Drill.Boxes.Num());
        for (const auto& Box : Drill.Boxes) Boxes.Add(ToAabb(Box));
        const std::span<Aabb> View(Boxes.GetData(),size_t(Boxes.Num()));
        return gametools::math::partition_face_component(View,UE_KINDA_SMALL_NUMBER).size() == View.size();
    }

    FVector FPartGeometry::LocalBurialSample() const
    {
        // 埋入判定取首盒中心，形心可能落在孔内。
        return Drill.Boxes.IsEmpty() ? FVector::ZeroVector : Drill.Boxes[0].GetCenter();
    }

    FVector FPartGeometry::LocalFooting(int32 Index, FVector Down) const
    {
        check(Index >= 0 && Index < 9);
        const int32 Axis = FMath::Abs(Module::Solid::PrimarySide(Down))-1;
        FVector Local = FVector::ZeroVector;
        Local[Axis] = FMath::Sign(Down[Axis]);
        Local[(Axis+1)%3] = Index%3-1;
        Local[(Axis+2)%3] = Index/3-1;
        return Local*StockBounds().GetExtent();
    }

    FVector FPiece::Footing(int32 Index) const
    {
        const auto Facing = Module::Orientation(*this);
        const auto Local = LocalFooting(Index,Facing.UnrotateVector(-FVector::UpVector));
        return FVector(LocalCm)+SubCm+Facing.RotateVector(Local);
    }

    bool FPiece::HasFooting(int32 Index) const
    {
        return GroundModule() && ContainsLocal(Pose().InverseTransformPosition(Floor.TransformPosition(Footing(Index))));
    }

    FBox FPiece::WorldBounds() const
    {
        const FBox Local = Kind == EPart::Module ? StockBounds() : FBox(FVector::ZeroVector,FVector::ZeroVector);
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
        if (Part.Drill.Edited() && Part.StockBounds().ComputeSquaredDistanceToPoint(Local) > Limit)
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
