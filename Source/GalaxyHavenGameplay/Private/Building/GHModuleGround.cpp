#include "Building/GHModuleGround.h"
#include "Building/GHBuildValidation.h"
#include "Building/GHPartShape.h"
#include "Engine/World.h"
#include "Planet/GHHomeScene.h"

namespace GH::Building::Module
{
    namespace
    {
        struct FFootprint
        {
            FVector Points[9];
            FVector Center = FVector::ZeroVector;
            double Reach = 0.;
        };

        // 每种原型只计算一次。取实体底盒内的最远分散点，锥顶、弧墙和栏杆的空心处不设支点。
        FFootprint MakeFootprint(const FPiece& Part)
        {
            FFootprint Result;
            TArray<FVector> Sample;
            const double Height = Extent(Part).Z;
            double Total = 0.;
            FBox Bounds(ForceInit);
            for (const auto& Box : Boxes(Part))
            {
                if (FMath::Abs(Box.Center.Z-Box.Extent.Z+Height) > .01) continue;
                const FVector Middle(Box.Center.X,Box.Center.Y,0.);
                const double Area = Box.Extent.X*Box.Extent.Y;
                Result.Center += Middle*Area;
                Total += Area;
                for (int32 I = 0; I < 9; ++I)
                {
                    const auto Inset = [](double E) { return E-FMath::Min(4.,E*.25); };
                    const auto Point = Middle+FVector((I/3-1)*Inset(Box.Extent.X),(I%3-1)*Inset(Box.Extent.Y),0.);
                    Bounds += Point;
                    Sample.Add(Point);
                }
            }
            check(Total > 0. && Sample.Num() >= 9);
            Result.Center /= Total;
            Result.Reach = FMath::Clamp(Bounds.GetSize().GetMax()*.06,4.,24.);
            TArray<double> Distance;
            Distance.Init(DBL_MAX,Sample.Num());
            FVector From = Result.Center;
            for (auto& Point : Result.Points)
            {
                int32 Best = INDEX_NONE;
                for (int32 I = 0; I < Sample.Num(); ++I)
                {
                    Distance[I] = FMath::Min(Distance[I],FVector::DistSquared(Sample[I],From));
                    if (Best == INDEX_NONE || Distance[I] > Distance[Best]) Best = I;
                }
                Point = From = Sample[Best];
                Distance[Best] = -1.; // 表面中心也可能是候选点，最后一轮不能重复取首个角点。
            }
            return Result;
        }

        const FFootprint& Footprint(EGHShape Shape)
        {
            static const auto Table = []
            {
                TMap<EGHShape,FFootprint> Shapes;
                FPiece Prototype;
                Prototype.Kind = EPart::Module;
                for (const auto& D : Catalog())
                {
                    Prototype.Spec.Shape = D.Shape;
                    Shapes.Add(D.Shape,MakeFootprint(Prototype));
                }
                return Shapes;
            }();
            return Table.FindChecked(Shape);
        }
    }

    FVector Footing(const FPiece& Part, int32 Index)
    {
        return Geometry::Turn(Footprint(Part.Spec.Shape).Points[Index],Part.Rotation/6);
    }

    FVector BearingCenter(const FPiece& Part)
    {
        return Geometry::Turn(Footprint(Part.Spec.Shape).Center,Part.Rotation/6);
    }

    EPlacement Ground(const UWorld& World, const FHitResult& Hit, int32 Turns, FPiece& Part)
    {
        if (Part.Id <= 0 || Part.Kind != EPart::Module || !Cost(Part.Spec) || Turns < 0 || Turns >= 24 ||
            Hit.ImpactPoint.ContainsNaN() || !Hit.ImpactNormal.IsNormalized()) return EPlacement::Invalid;
        if (!Hit.bBlockingHit || Hit.bStartPenetrating || !Hit.GetComponent() ||
            !Hit.GetComponent()->ComponentHasTag(TEXT("HomeSurface"))) return EPlacement::NeedFloor;
        const auto Up = (Hit.ImpactPoint-Planet::HomeCenter).GetSafeNormal();
        if (Up.IsNearlyZero() || Up.Dot(Hit.ImpactNormal) < Tuning(World).MinGroundDot) return EPlacement::Uneven;
        // 先按当地重力筛掉陡坡，再贴合命中面。单用径向轴会让坡面上仅一排支点接地。
        const FVector Surface = Hit.ImpactNormal;
        const auto North = FRotationMatrix::MakeFromZX(Surface,
            FMath::Abs(Surface.Z) < .99 ? FVector::UpVector : FVector::ForwardVector).ToQuat();
        Part.Floor = FTransform(North,Hit.ImpactPoint);
        Part.FloorId = Part.Id;
        Part.HostId = Part.LinkId = 0;
        Part.Rotation = uint8(Turns % 4 * 6);
        Part.LocalCm = FIntVector(0,0,FMath::RoundToInt(Extent(Part).Z));
        return EPlacement::Ready;
    }

    void AlignGround(TConstArrayView<FPiece> Parts, FPiece& Part)
    {
        if (!Part.GroundModule()) return;
        constexpr double Pitch = 20.;
        constexpr double Radius = 600.;
        const FVector Point = Part.Floor.GetLocation();
        const FVector Up = Part.Floor.GetUnitAxis(EAxis::Z);
        TArray<const FPiece*,TInlineAllocator<16>> Nearby;
        const FPiece* Anchor = nullptr;
        double Best = Radius*Radius;
        for (const auto& P : Parts)
        {
            if (!P.Fixed() || !P.GroundModule() || P.Id == Part.Id) continue;
            const auto Delta = Point - P.Floor.GetLocation();
            const double D = Delta.SizeSquared();
            if (D > Radius*Radius) continue;
            Nearby.Add(&P);
            if (D > Best || (D == Best && Anchor && P.Id > Anchor->Id) ||
                FMath::Abs(P.Floor.GetUnitAxis(EAxis::Z).Dot(Delta)) > 40. ||
                Up.Dot(P.Floor.GetUnitAxis(EAxis::Z)) < .9986) continue;
            Best = D;
            Anchor = &P;
        }
        if (!Anchor) return;

        // 按边缘对齐，宽度为 1 m 和 2 m 的板也能共边，不会留下半格的缝隙。
        const auto Half = [](const FPiece& P)
        {
            auto E = P.Extent();
            if (P.Rotation % 12) Swap(E.X,E.Y);
            return E;
        };
        const FVector Offset = Half(Part)-Half(*Anchor);
        const FVector Local = Anchor->Floor.InverseTransformPosition(Point);
        const auto Snap = [](double V, double Bias) { return FMath::RoundToDouble((V-Bias)/Pitch)*Pitch+Bias; };
        const FVector Center(Snap(Local.X,Offset.X),Snap(Local.Y,Offset.Y),FMath::Abs(Local.Z) <= 3. ? 0. : Local.Z);

        // 先试最近格，若撞到已有实体，只在指针周围尝试一圈。最终占位和地形仍由正式校验确认。
        Best = FMath::Square(Pitch*1.25);
        FPiece Candidate = Part;
        for (const int32 X : {0,-1,1})
        for (const int32 Y : {0,-1,1})
        {
            const auto Next = Center + FVector(X*Pitch,Y*Pitch,0.);
            const double D = (Next-Local).SizeSquared2D();
            if (D >= Best) continue;
            Candidate.Floor = FTransform(Anchor->Floor.GetRotation(),Anchor->Floor.TransformPosition(Next));
            if (Nearby.ContainsByPredicate([&](const FPiece* Other) {
                return Validation::Overlaps(*Other,Candidate,.01);
            })) continue;
            Part.Floor = Candidate.Floor;
            if (!X && !Y) return;
            Best = D;
        }
    }

    uint16 GroundContacts(const UWorld& World, const FPiece& Part, bool& bBuried)
    {
        bBuried = false;
        const auto Up = Part.Floor.GetUnitAxis(EAxis::Z);
        const double Reach = Footprint(Part.Spec.Shape).Reach;
        const double MaxRise = FMath::Min(Reach,Extent(Part).Z);
        const auto Settings = Tuning(World);
        uint16 Mask = 0;
        for (int32 I = 0; I < 9; ++I)
        {
            if (!Part.HasFooting(I)) continue;
            const FVector P = Part.Floor.TransformPosition(Part.Footing(I));
            FHitResult Hit;
            if (!World.LineTraceSingleByObjectType(Hit,P+Up*(Reach+10.),P-Up*Reach,
                FCollisionObjectQueryParams(ECC_WorldStatic),FCollisionQueryParams(SCENE_QUERY_STAT(ModuleGround),true)) ||
                !Hit.GetComponent() || !Hit.GetComponent()->ComponentHasTag(TEXT("HomeSurface"))) continue;
            if (Hit.bStartPenetrating || Up.Dot(Hit.ImpactPoint-P) > MaxRise) bBuried = true;
            const auto Vertical = (P-Planet::HomeCenter).GetSafeNormal();
            if (Hit.bStartPenetrating || (Up.Dot(Hit.ImpactNormal) >= Settings.MinGroundDot &&
                Vertical.Dot(Hit.ImpactNormal) >= Settings.MinGroundDot)) Mask |= 1 << I;
        }
        return Mask;
    }

    EPlacement CheckGround(const UWorld& World, FPiece& Part)
    {
        if (!Part.GroundModule() || !Cost(Part.Spec) || Part.Rotation >= 24 || Part.Rotation%6 ||
            !Part.Floor.IsValid() || !Part.Floor.GetScale3D().Equals(FVector::OneVector) ||
            Part.LocalCm != FIntVector(0,0,FMath::RoundToInt(Extent(Part).Z))) return EPlacement::Invalid;
        bool bBuried;
        const uint16 Mask = GroundContacts(World,Part,bBuried);
        if (bBuried) return EPlacement::Uneven;
        if (!Mask) return EPlacement::NeedSupport;
        Part.Contacts = Mask;
        return EPlacement::Ready;
    }
}
