#include "Building/GHPartShape.h"
#include "Building/GHStockSolid.h"
#include "Inventory/GHStock.h"

namespace GH::Building::Module
{
    TConstArrayView<FShapeDefinition> Catalog()
    {
        const auto Size = [](int32 Cells) { return FIntVector(PitchCm,PitchCm,Cells*PitchCm); };
        static const FShapeDefinition List[] = {
            {EGHShape::Cube, INVTEXT("20 cm"), Size(1)},
            {EGHShape::Rod1, INVTEXT("1 m"), Size(5)},
            {EGHShape::Rod2, INVTEXT("2 m"), Size(10)},
            {EGHShape::Rod4, INVTEXT("4 m"), Size(20)}
        };
        return MakeArrayView(List);
    }

    const FShapeDefinition* Find(EGHShape Shape)
    {
        const auto List = Catalog();
        const int32 Index = int32(Shape)-1;
        return List.IsValidIndex(Index) && List[Index].Shape == Shape ? &List[Index] : nullptr;
    }

    double StockCm(EGHShape Shape)
    {
        const auto* Def = Find(Shape);
        return Def ? Def->Size.Z : 0.;
    }

    double EndCm(const FGHPartSpec& Spec)
    {
        return Spec.EndCm == 0. ? StockCm(Spec.Shape) : Spec.EndCm;
    }

    double SpanCm(const FGHPartSpec& Spec)
    {
        return EndCm(Spec)-Spec.StartCm;
    }

    double RequiredCm(const FGHPartSpec& Spec)
    {
        return SpanCm(Spec);
    }

    bool ValidSpec(const FGHPartSpec& Spec)
    {
        const double StockLength = StockCm(Spec.Shape);
        return StockLength > 0. && Stock::ValidMaterial(Spec.Material) && Spec.Finish <= 1 &&
            FMath::IsFinite(Spec.StartCm) && FMath::IsFinite(Spec.EndCm) &&
            Spec.StartSlope.IsZero() && Spec.EndSlope.IsZero() &&
            Spec.StartCm >= 0. && EndCm(Spec) <= StockLength && SpanCm(Spec) > ContactToleranceCm;
    }

    FBox Solid::Bounds(const FGHPartSpec& Spec)
    {
        const FVector Half(HalfWidth,HalfWidth,SpanCm(Spec)*.5);
        return FBox(-Half,Half);
    }

    FVector Extent(const FPiece& Part)
    {
        return Solid::Bounds(Part.Spec).GetExtent();
    }

    FQuat Orientation(uint8 Rotation)
    {
        // 这些基准姿态只给换轴和整转快捷操作使用，连续旋转始终叠加在该姿态上。
        static const FQuat Face[] = {
            FQuat::Identity,
            FQuat(FVector::ForwardVector,UE_DOUBLE_PI),
            FQuat(FVector::RightVector,UE_DOUBLE_HALF_PI),
            FQuat(FVector::RightVector,-UE_DOUBLE_HALF_PI),
            FQuat(FVector::ForwardVector,-UE_DOUBLE_HALF_PI),
            FQuat(FVector::ForwardVector,UE_DOUBLE_HALF_PI)
        };
        static const FQuat Yaw[] = {
            FQuat::Identity, FQuat(FVector::UpVector,UE_DOUBLE_HALF_PI),
            FQuat(FVector::UpVector,UE_DOUBLE_PI), FQuat(FVector::UpVector,-UE_DOUBLE_HALF_PI)
        };
        return Yaw[(Rotation/6)%4]*Face[Rotation%6];
    }

    FQuat Orientation(const FPiece& Part)
    {
        return Orientation(Part.Rotation)*Part.Twist;
    }

    FVector OrientedExtent(const FPiece& Part)
    {
        return Solid::Bounds(Part.Spec).TransformBy(FTransform(Orientation(Part))).GetExtent();
    }

    FTransform Pose(const FPiece& Part)
    {
        return {Part.Floor.GetRotation()*Orientation(Part),
                Part.Floor.TransformPosition(FVector(Part.LocalCm)+Part.SubCm)};
    }

    bool SetCenter(FPiece& Part, FVector LocalCenter)
    {
        if (LocalCenter.ContainsNaN() || LocalCenter.GetAbsMax() > MAX_int32-1024.) return false;
        Part.LocalCm = FIntVector(FMath::RoundToInt(LocalCenter.X),FMath::RoundToInt(LocalCenter.Y),
            FMath::RoundToInt(LocalCenter.Z));
        Part.SubCm = LocalCenter-FVector(Part.LocalCm);
        return true;
    }

    TArray<FBoxPart> Boxes(const FPiece& Part)
    {
        const FBox Region = Solid::Bounds(Part.Spec);
        return {{Region.GetCenter(),Region.GetExtent()}};
    }

    bool MeasureSpan(FGHPartSpec& Spec, FQuat& WorldRotation, FVector Start, FVector End,
        FVector StartNormal, FVector EndNormal, FVector SideHint)
    {
        if (Start.ContainsNaN() || End.ContainsNaN() || SideHint.ContainsNaN() ||
            !StartNormal.IsNormalized() || !EndNormal.IsNormalized()) return false;
        const FVector Delta = End-Start;
        const double Length = Delta.Size();
        if (!FMath::IsFinite(Length) || Length <= ContactToleranceCm) return false;
        const FVector Z = Delta/Length;
        // 法线只用于选取方材的横向，端面始终垂直于连接两点的轴线。
        if (SideHint.Cross(Z).IsNearlyZero()) SideHint = StartNormal.Cross(Z);
        if (SideHint.Cross(Z).IsNearlyZero()) SideHint = EndNormal.Cross(Z);
        WorldRotation = SideHint.Cross(Z).IsNearlyZero() ?
            FRotationMatrix::MakeFromZ(Z).ToQuat() : FRotationMatrix::MakeFromZX(Z,SideHint).ToQuat();
        Spec.StartCm = 0.;
        const double Whole = FMath::RoundToDouble(Length);
        Spec.EndCm = FMath::IsNearlyEqual(Length,Whole,UE_DOUBLE_SMALL_NUMBER) ? Whole : Length;
        Spec.StartSlope = Spec.EndSlope = FVector2D::ZeroVector;
        return true;
    }

    bool Span(FPiece& Part, FVector Start, FVector End, FVector StartNormal, FVector EndNormal, FVector SideHint)
    {
        FQuat Facing;
        auto Spec = Part.Spec;
        if (!Part.Floor.IsValid() || !MeasureSpan(Spec,Facing,Start,End,StartNormal,EndNormal,SideHint) ||
            !ValidSpec(Spec) || !SetCenter(Part,Part.Floor.InverseTransformPosition((Start+End)*.5))) return false;
        Part.Kind = EPart::Module;
        Part.Spec = Spec;
        Part.Rotation = 0;
        Part.Twist = Part.Floor.GetRotation().Inverse()*Facing;
        return true;
    }

    bool Shorten(FPiece& Part, bool bCutStart, double NewLengthCm)
    {
        if (Part.Kind != EPart::Module || !Part.Fixed() || !ValidSpec(Part.Spec) ||
            !FMath::IsFinite(NewLengthCm) || NewLengthCm <= ContactToleranceCm ||
            NewLengthCm >= SpanCm(Part.Spec)-UE_DOUBLE_SMALL_NUMBER) return false;

        auto Next = Part;
        const double Removed = SpanCm(Part.Spec)-NewLengthCm;
        if (bCutStart) Next.Spec.StartCm += Removed;
        else Next.Spec.EndCm = Part.Spec.StartCm+NewLengthCm;
        const FVector Shift(0.,0.,(bCutStart ? .5 : -.5)*Removed);
        if (!ValidSpec(Next.Spec) || !SetCenter(Next,FVector(Part.LocalCm)+Part.SubCm+
            Orientation(Part).RotateVector(Shift))) return false;
        if (Next.Drill.Edited())
        {
            for (auto& Region : Next.Drill.Boxes) Region = Region.ShiftBy(-Shift);
            if (!Solid::RestrictDrill(Next) || Next.Drill.Remaining <= 0.f) return false;
        }
        Part = MoveTemp(Next);
        return true;
    }
}
