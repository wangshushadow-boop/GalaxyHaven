#include "Building/GHBuildGeometry.h"
#include "Building/GHBuildingGrid.h"
#include "Building/GHPartShape.h"
#include "Building/GHStockSolid.h"
#include "GameToolsSpace.h"
#include <span>

namespace
{
    using FLocalBoxes = TArray<GH::Aabb,TInlineAllocator<8>>;

    FLocalBoxes LocalBoxes(const FGHDrillShape& Shape, FQuat Rotation = FQuat::Identity)
    {
        FLocalBoxes Boxes;
        Boxes.Reserve(Shape.NumBoxes());
        const FTransform Into(Rotation);
        const bool bLocal = Rotation.IsIdentity(0.);
        for (const auto& Box : Shape.Regions())
            Boxes.Add(GH::ToAabb(bLocal ? Box : Box.TransformBy(Into)));
        return Boxes;
    }

    bool ValidLayer(const FGHDrillShape& Shape, const FBox& Stock)
    {
        if (!Shape.Valid(&Stock)) return false;
        // 位图只从已验证的格域生成，体积由占用位确定，合并区不需要再做两两相交检查。
        if (!Shape.Edited() || Shape.Voxelized()) return true;
        const auto Boxes = LocalBoxes(Shape);
        const auto Volume = gametools::math::solid_volume({Boxes.GetData(),size_t(Boxes.Num())},
            GH::ToAabb(Stock),UE_DOUBLE_SMALL_NUMBER);
        return Volume && *Volume < Stock.GetVolume() &&
            FMath::IsNearlyEqual(*Volume/Stock.GetVolume(),double(Shape.Remaining),1.e-6);
    }
}

bool FGHDrillShape::Covers(const FGHDrillShape& Other, FQuat Rotation) const
{
    if (!Edited() || Other.Remaining == 0.f) return true;
    if (!Other.Edited() || Remaining == 0.f) return false;
    const auto Outer = LocalBoxes(*this);
    const auto Inner = LocalBoxes(Other,Rotation);
    return gametools::math::covers_solid({Outer.GetData(),size_t(Outer.Num())},
        {Inner.GetData(),size_t(Inner.Num())});
}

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

    FBox FPartGeometry::SolidBoundsIn(const FTransform& Into) const
    {
        if (!Drill.Edited()) return StockBounds().TransformBy(Into);
        FBox Bounds(ForceInit);
        for (const auto& Region : Drill.Regions()) Bounds += Region.TransformBy(Into);
        return Bounds;
    }

    FGHRegionView FPartGeometry::Regions(FBox& Stock, bool bUndrilled) const
    {
        Stock = StockBounds();
        if (!bUndrilled && Drill.Edited()) return Drill.Regions();
        return {nullptr,&Stock};
    }

    FBox FPartGeometry::LocalBox(int32 Index) const
    {
        return Drill.Edited() ? Drill.Box(Index) : StockBounds();
    }

    bool FPartGeometry::ContainsLocal(const FVector& Point) const
    {
        if (!StockBounds().ExpandBy(Module::ContactToleranceCm).IsInsideOrOn(Point)) return false;
        if (!Drill.Edited()) return true;
        for (const auto& Box : Drill.Regions())
            if (Box.ExpandBy(Module::ContactToleranceCm).IsInsideOrOn(Point)) return true;
        return false;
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
        for (const FBox& Box : Drill.Regions()) Volume += Box.GetVolume();
        return Volume;
    }

    FVector FPartGeometry::LocalCentroid() const
    {
        if (!Drill.Edited()) return FVector::ZeroVector;
        FVector Total = FVector::ZeroVector;
        double Volume = 0.;
        for (const FBox& Box : Drill.Regions())
        {
            const double Amount = Box.GetVolume();
            Volume += Amount;
            Total += Box.GetCenter()*Amount;
        }
        return Volume > 0. ? Total/Volume : FVector::ZeroVector;
    }

    bool FPartGeometry::ValidGeometry() const
    {
        if (!Module::ValidSpec(Spec)) return false;
        const FBox Stock = StockBounds();
        if (!ValidLayer(Drill,Stock)) return false;
        return !Undamaged.IsSet() || (Drill.Edited() && ValidLayer(*Undamaged,Stock) &&
            Undamaged->Covers(Drill) && !Drill.Covers(*Undamaged));
    }

    void FPartGeometry::MirrorY()
    {
        const auto Reflect = [this](FGHDrillShape& Shape)
        {
            if (!Shape.NumBoxes()) return;
            for (auto& Box : Shape.Materialize())
            {
                const double Low = Box.Min.Y;
                Box.Min.Y = -Box.Max.Y;
                Box.Max.Y = -Low;
            }
            Shape.Optimize(StockBounds());
        };
        Reflect(Drill);
        if (Undamaged.IsSet()) Reflect(*Undamaged);
    }

    bool FPartGeometry::Connected() const
    {
        if (!Drill.Edited()) return true;
        if (!Drill.NumBoxes()) return false;
        // 分区会重排输入，不能改动接地采样和同步使用的余盒顺序。
        auto Boxes = LocalBoxes(Drill);
        const std::span<Aabb> View(Boxes.GetData(),size_t(Boxes.Num()));
        return gametools::math::partition_face_component(View,UE_KINDA_SMALL_NUMBER).size() == View.size();
    }

    FVector FPartGeometry::LocalBurialSample() const
    {
        const int32 Count = Drill.NumBoxes();
        if (!Count) return FVector::ZeroVector;
        auto First = Drill.Box(0);
        if (Count == 1) return First.GetCenter();
        // 合盒顺序和分界会变化。取最小实体角上的首格内部，避免形心落在孔内。
        for (int32 I = 1; I < Count; ++I)
        {
            const auto Box = Drill.Box(I);
            if (Axes(Box.Min) < Axes(First.Min)) First = Box;
        }
        return First.Min+First.GetExtent().ComponentMin(FVector(Geometry::DrillStepCm*.5));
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

    void FPieceState::RemapSupports(TFunctionRef<int32(int32)> Map)
    {
        int32 Kept = 0;
        for (int32 I = 0, Count = SupportCount(); I < Count; ++I)
        {
            const int32 Lower = Map(SupportAt(I));
            if (!Lower) continue;
            if (!Kept) HostId = Lower;
            else if (Kept == 1) LinkId = Lower;
            else ExtraSupports[Kept-2] = Lower;
            ++Kept;
        }
        if (!Kept) HostId = 0;
        if (Kept < 2) LinkId = 0;
        ExtraSupports.SetNum(FMath::Max(0,Kept-2),EAllowShrinking::No);
    }

    FTransform FPieceState::Pose() const
    {
        return {Floor.GetRotation()*Module::Orientation(*this),
                Floor.TransformPosition(FVector(LocalCm)+SubCm)};
    }

    FPiece Geometry::PlacedShape(const FPieceState& Source, FGHDrillShape Shape)
    {
        FPiece P;
        P.Kind = Source.Kind;
        P.Id = Source.Id;
        P.FloorId = Source.FloorId;
        P.Floor = Source.Floor;
        P.Spec = Source.Spec;
        P.Drill = MoveTemp(Shape);
        P.LocalCm = Source.LocalCm;
        P.SubCm = Source.SubCm;
        P.Rotation = Source.Rotation;
        P.Twist = Source.Twist;
        return P;
    }

    bool Geometry::BlastHits(const FPiece& Part, FVector Center, double Radius)
    {
        const double Limit = Radius*Radius;
        if (!Part.Fixed() || Part.Kind != EPart::Module || !Module::ValidSpec(Part.Spec) ||
            Center.ContainsNaN() || Radius <= 0. || !FMath::IsFinite(Limit)) return false;
        const auto Local = Part.Pose().InverseTransformPosition(Center);
        if (Part.Drill.Edited() && Part.StockBounds().ComputeSquaredDistanceToPoint(Local) >= Limit) return false;
        return Part.BoxCount() && Part.LocalDistanceSquared(Local) < Limit;
    }

    bool Geometry::FindSolidTargets(const FBuildingGrid* Grid, TConstArrayView<FPiece> Parts,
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
            int32 Last = 0;
            for (const auto& Part : Pieces)
            {
                if (Part.Id <= Last || Part.Kind != EPart::Module) return EPlacement::Invalid;
                Last = Part.Id;
                if (Part.Fixed() && (!Part.Floor.IsValid() || !Part.ValidGeometry())) return EPlacement::Invalid;
            }
        }
        TArray<int32> Indices;
        if (!Geometry::FindSolidTargets(Grid,Pieces,Center,Radius,&Indices)) return EPlacement::Miss;
        FStructureEdit Next;
        const auto Status = Geometry::BlastParts(Pieces,Indices,Center,Radius,Next);
        if (Status != EPlacement::Ready) return Status;
        Edit = MoveTemp(Next);
        return EPlacement::Ready;
    }
}
