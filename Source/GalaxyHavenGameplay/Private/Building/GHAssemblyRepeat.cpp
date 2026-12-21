#include "Building/GHAssemblyRepeat.h"
#include "Building/GHBlueprintInternal.h"
#include "Building/GHBuildGeometry.h"

namespace GH::Building::Blueprint
{
    static EPlacement AssemblyPitch(const FBlueprintDesign& Source, bool bMirror, FInt64Point& Pitch)
    {
        // 镜像三角板会换边。按正式装配后的实际实体取宽度，不能用目录外接盒或构件中心距。
        FConstructionPlan Mirrored;
        TConstArrayView<FPiece> Parts = Source.Parts;
        if (bMirror)
        {
            FPiece Origin;
            Origin.Id = Origin.FloorId = 1;
            const auto Status = Expand({Origin},Source,Origin,0,true,nullptr,Mirrored);
            if (Status != EPlacement::Ready) return Status;
            Parts = Mirrored.Added;
        }
        FBox Bounds(ForceInit);
        for (const auto& P : Parts)
            for (const auto& Box : P.CollisionBoxes())
            {
                const int32 Turns = P.Rotation / 6;
                Bounds += FVector(P.LocalCm) + Geometry::Turn(Box.Center - Box.Extent,Turns);
                Bounds += FVector(P.LocalCm) + Geometry::Turn(Box.Center + Box.Extent,Turns);
            }
        if (!Bounds.IsValid) return EPlacement::Invalid;
        const auto Size = Bounds.GetSize();
        Pitch = {FMath::RoundToInt64(Size.X),FMath::RoundToInt64(Size.Y)};
        return Pitch.X > 0 && Pitch.Y > 0 ? EPlacement::Ready : EPlacement::Invalid;
    }

    EPlacement RepeatAssembly(const FBlueprintDesign& Source, const FPiece& Anchor, int32 Quarters, bool bMirror,
        FVector Eye, FVector Aim, FVector EndAim, FIntPoint& End, FBlueprintDesign& Result)
    {
        if (Source.Parts.Num() > Construction::MaxPieces) return EPlacement::Limit;
        if (Quarters < 0 || Quarters >= 4 || Eye.ContainsNaN() || !Aim.IsNormalized() || !EndAim.IsNormalized() ||
            Source.Parts.ContainsByPredicate([](const FPiece& P){ return P.FloorId || P.Kind != EPart::Module; }))
            return EPlacement::Invalid;
        const auto Layout = ValidateLayout(Source);
        if (Layout != EPlacement::Ready) return Layout;
        if (!Anchor.Fixed() || Anchor.Id <= 0 || Anchor.FloorId <= 0 || !Anchor.Floor.IsValid() ||
            !Anchor.Floor.GetScale3D().Equals(FVector::OneVector)) return EPlacement::NeedSupport;

        const FVector Up = Anchor.Floor.GetUnitAxis(EAxis::Z);
        const double Height = Up.Dot(Anchor.Pose().GetLocation()-Eye) + Anchor.Extent().Z;
        const double StartZ = Up.Dot(Aim), EndZ = Up.Dot(EndAim);
        if (FMath::Abs(StartZ) < .0001 || FMath::Abs(EndZ) < .0001) return EPlacement::Miss;
        const double StartT = Height/StartZ, EndT = Height/EndZ;
        if (!FMath::IsFinite(StartT) || !FMath::IsFinite(EndT) || StartT <= 0. || EndT <= 0. ||
            StartT > 3000. || EndT > 3000.) return EPlacement::TooFar;
        const FVector Drag = Anchor.Floor.InverseTransformVectorNoScale(EndAim*EndT-Aim*StartT);
        auto Local = Geometry::Turn(Drag,4-Quarters);
        if (bMirror) Local.Y = -Local.Y;
        FInt64Point Pitch;
        const auto Measured = AssemblyPitch(Source,bMirror,Pitch);
        if (Measured != EPlacement::Ready) return Measured;
        const double X = Local.X / Pitch.X, Y = Local.Y / Pitch.Y;
        const int32 Axis = FMath::Abs(X) >= FMath::Abs(Y) ? 0 : 1;
        const double Distance = Axis == 0 ? X : Y;
        const int32 Steps = FMath::RoundToInt(FMath::Abs(Distance));
        if (Steps >= Construction::MaxSide || Source.Parts.Num() > Construction::MaxPieces/(Steps+1))
            return EPlacement::Limit;
        const int32 Sign = Distance < 0. ? -1 : 1;
        const int64 Stride = Sign * (Axis == 0 ? Pitch.X : Pitch.Y);
        FBlueprintDesign Pending;
        Pending.Parts.Reserve((Steps+1)*Source.Parts.Num());
        for (int32 I = 0; I <= Steps; ++I)
        {
            const int32 Base = Pending.Parts.Num();
            for (const auto& Original : Source.Parts)
            {
                const int64 Position = int64(Original.LocalCm[Axis]) + I*Stride;
                if (Position < MIN_int32+1024 || Position > MAX_int32-1024) return EPlacement::Limit;
                auto& P = Pending.Parts.Add_GetRef(Original);
                P.LocalCm[Axis] = int32(Position);
                P.Id += Base;
                if (P.HostId) P.HostId += Base;
                if (P.LinkId) P.LinkId += Base;
            }
        }
        End = Axis == 0 ? FIntPoint(Sign*Steps,0) : FIntPoint(0,Sign*Steps);
        Result = MoveTemp(Pending);
        return EPlacement::Ready;
    }
}
