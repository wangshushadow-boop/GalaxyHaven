#include "Building/GHBlueprintInternal.h"
#include "Building/GHModuleGround.h"
#include "Building/GHModulePlacement.h"
#include "Building/GHPartShape.h"

namespace GH::Building::Blueprint
{
    EPlacement FitAssembly(TConstArrayView<FPiece> Scene,const FHitResult& Hit,
        const FBlueprintDesign& Source,FGHBuildRequest& R,FPiece& Anchor,FBlueprintDesign& Design,
        FVector& Contact, const FBuildingGrid* Grid, Module::FSnapGuide* Guide)
    {
        if (!Source.CanPlace() || R.Turns>=24 || !R.Twist.IsNormalized()) return EPlacement::Invalid;
        const auto* Box = Cast<UGHBuildingBox>(Hit.GetComponent());
        if (Box)
        {
            if (!Scene.IsValidIndex(Box->PieceIndex)) return EPlacement::Stale;
            Anchor = Scene[Box->PieceIndex];
            if (!Anchor.Fixed() || !Anchor.Owns(Box)) return EPlacement::Stale;
            R.TargetId = Anchor.Id;
        }
        const FQuat Spin = Module::Orientation(Module::EncodeRotation(R.Turns))*R.Twist;
        const auto Frame = Box ? Anchor.Floor.GetRotation() : Module::GravityFrame(Hit.ImpactPoint);
        const auto Normal = Frame.UnrotateVector(Hit.ImpactNormal);
        int32 Pivot = 0;
        double Nearest = DBL_MAX;
        Design = Source;
        for (int32 I=0; I<Design.Parts.Num(); ++I)
        {
            auto& P = Design.Parts[I];
            Orient(P,FTransform::Identity,0,R.bMirror);
            P.Twist = (Spin*P.Twist).GetNormalized();
            if (!Module::SetCenter(P,Spin.RotateVector(FVector(P.LocalCm)+P.SubCm))) return EPlacement::Limit;
            // 选择最靠近接触平面的实体，整组在岩壁上也用同一个落点。
            const double Near = P.Pose().GetLocation().Dot(Normal)-
                Module::Orientation(P).UnrotateVector(Normal).GetAbs().Dot(Module::Extent(P));
            if (Near < Nearest-.001) { Nearest = Near; Pivot = I; }
        }
        auto Reference = Design.Parts[Pivot];
        Reference.Id = Scene.Num() ? Scene.Last().Id+1 : 1;
        if (Box)
        {
            const auto Fit = Module::AlignFace(Anchor,Hit.ImpactPoint,Hit.ImpactNormal,0,Reference,
                R.FaceOffset,Reference.Twist,true,false,&Contact,Guide);
            if (Fit!=EPlacement::Ready) return Fit;
        }
        else
        {
            const auto Seat = Module::Ground(Hit,0,Reference,Reference.Twist,R.bFreeAlign);
            if (Seat!=EPlacement::Ready) return Seat;
            if (!R.bFreeAlign) Module::AlignGround(Scene,Reference,&Hit,Grid);
            Module::OffsetOnSurface(Reference,R.FaceOffset);
            Anchor = {};
            Anchor.Kind = EPart::Module;
            Anchor.Floor = Reference.Floor;
            Contact = Anchor.Floor.GetLocation();
        }
        const FVector Offset = FVector(Reference.LocalCm)+Reference.SubCm-Design.Parts[Pivot].Pose().GetLocation();
        for (auto& P : Design.Parts)
            if (!Module::SetCenter(P,P.Pose().GetLocation()+Offset)) return EPlacement::Limit;
        R.ExpectedFloor = Anchor.Floor.GetLocation();
        R.LocalCm = Reference.LocalCm;
        return EPlacement::Ready;
    }
}
