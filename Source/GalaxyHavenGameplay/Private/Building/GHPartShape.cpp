#include "Building/GHPartShape.h"
#include "Building/GHRigidPlacement.h"
#include "Building/GHStockSolid.h"
#include "Inventory/GHStock.h"
#include "GameToolsSpace.h"
#include <map>
#include <tuple>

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
        static_assert(UE_ARRAY_COUNT(List) == Stock::LengthCount);
        return MakeArrayView(List);
    }

    const FShapeDefinition* Find(EGHShape Shape)
    {
        const int32 Index = ShapeIndex(Shape);
        return Index == INDEX_NONE ? nullptr : &Catalog()[Index];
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

    bool ValidSpec(const FGHPartSpec& Spec)
    {
        const double StockLength = StockCm(Spec.Shape);
        return StockLength > 0. && Stock::ValidMaterial(Spec.Material) && Spec.Finish <= 1 &&
            FMath::IsFinite(Spec.StartCm) && FMath::IsFinite(Spec.EndCm) &&
            Spec.StartCm >= 0. && EndCm(Spec) <= StockLength && SpanCm(Spec) > ContactToleranceCm;
    }

    uint8 EncodeRotation(int32 Turns)
    {
        return uint8(gametools::math::orthogonal_index(Turns));
    }

    FQuat Orientation(uint8 Rotation)
    {
        return ToRotation(gametools::math::orthogonal_rotation(Rotation));
    }

    FQuat MirrorY(FQuat Q)
    {
        return ToRotation(gametools::math::mirror_y(ToMath(Q)));
    }

    uint32 DistinctPoses(TConstArrayView<FPiece> Parts, TConstArrayView<uint8> Order)
    {
        // 只在更换设计时按完整规格编号，材质和截断位置不靠哈希值判等。
        std::map<std::tuple<EGHShape,uint8,uint8,double,double>,uint64> Kinds;
        TArray<gametools::building::PoseMember,TInlineAllocator<8>> Members;
        Members.Reserve(Parts.Num());
        for (const auto& Part : Parts)
        {
            const auto& Spec = Part.Spec;
            const auto Key = std::tuple{Spec.Shape,Spec.Material,Spec.Finish,Spec.StartCm,Spec.EndCm};
            const auto Grid = SideGrid(Spec);
            const auto Pose = Part.Pose();
            const auto Kind = Kinds.try_emplace(Key,Kinds.size()).first->second;
            Members.Add({ReadPose(Pose.GetLocation(),Pose.GetRotation()),Axes(Part.StockBounds().GetExtent()),
                Spec.StartCm,Kind,FMath::Abs(Grid.X+Grid.Y) > ContactToleranceCm});
        }
        const FPoseBoxes Boxes(Parts,Members);
        return gametools::building::distinct_poses({Members.GetData(),size_t(Members.Num())},
            {Order.GetData(),size_t(Order.Num())},ContactToleranceCm);
    }

    FVector TiltAxis(FQuat Rotation, bool bPreferY)
    {
        return FromAxes(gametools::building::tilt_axis(ReadRotation(Rotation),bPreferY));
    }

    FQuat Orientation(const FPieceState& Part)
    {
        return Orientation(Part.Rotation)*Part.Twist;
    }

    bool SetCenter(FPiece& Part, FVector LocalCenter)
    {
        if (!ValidCenter(LocalCenter)) return false;
        Part.LocalCm = FIntVector(FMath::RoundToInt(LocalCenter.X),FMath::RoundToInt(LocalCenter.Y),
            FMath::RoundToInt(LocalCenter.Z));
        Part.SubCm = LocalCenter-FVector(Part.LocalCm);
        return true;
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
        const auto Clip = [&](FGHDrillShape& Shape)
        {
            if (!Shape.Edited()) return true;
            for (auto& Region : Shape.Materialize()) Region = Region.ShiftBy(-Shift);
            return Solid::RestrictDrill(Shape,Next.StockBounds());
        };
        if (!Clip(Next.Drill) || !Next.BoxCount()) return false;
        if (Next.Undamaged.IsSet())
        {
            if (!Clip(*Next.Undamaged) || !Next.Undamaged->Covers(Next.Drill)) return false;
            if (Next.Drill.Covers(*Next.Undamaged)) Next.Undamaged.Reset();
        }
        if (!Next.ValidGeometry()) return false;
        Part = MoveTemp(Next);
        return true;
    }
}
