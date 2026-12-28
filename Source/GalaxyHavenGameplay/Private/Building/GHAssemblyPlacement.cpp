#include "Building/GHBlueprintInternal.h"
#include "Building/GHBlueprintLayout.h"
#include "Building/GHRigidPlacement.h"
#include "Building/GHPartShape.h"

namespace GH::Building::Blueprint
{
    EPlacement FitAssembly(TConstArrayView<FPiece> Scene,const FHitResult& Hit,
        const FPlacement& Source,FGHBuildRequest& R,FPiece& Anchor,TArray<FPiece>& Fitted,
        FGripFrame& Match, const FBuildingGrid* Grid)
    {
        if ((!Source.Layout && !Source.Design.CanPlace()) || R.Turns>=24 || !R.Twist.IsNormalized()) return EPlacement::Invalid;
        const auto* Box = Cast<UGHBuildingBox>(Hit.GetComponent());
        if (Box)
        {
            if (!Scene.IsValidIndex(Box->PieceIndex)) return EPlacement::Stale;
            Anchor = Scene[Box->PieceIndex];
            if (!Anchor.Fixed() || !Anchor.Owns(Box)) return EPlacement::Stale;
            R.TargetId = Anchor.Id;
        }
        const auto Rotation = Module::PlacementRotation(R.Turns,R.Twist.GetNormalized());
        const auto& Parts = Source.Design.Parts;
        TArray<gametools::building::PoseMember,TInlineAllocator<8>> Members;
        Members.Reserve(Parts.Num());
        Fitted.Reset(Parts.Num());
        for (int32 I=0; I<Parts.Num(); ++I)
        {
            const auto& Item = Parts[I];
            const auto* Cached = Source.Layout ? &Source.Layout->Members[I] : nullptr;
            auto& P = Fitted.AddDefaulted_GetRef();
            P.Kind = Item.Kind;
            P.Spec = Item.Spec;
            P.Id = Item.Id;
            P.FloorId = Item.FloorId;
            if (!Orient(P,Cached ? Cached->Pose : Item.Pose(),Rotation,Source.bMirror)) return EPlacement::Limit;
            // Orient 已将成员归入同一局部空间，直接沿用其中心和姿态。
            Members.Add({Module::ReadPose(FVector(P.LocalCm)+P.SubCm,P.Twist),
                Axes(Cached ? Cached->Half : P.Extent()),P.Spec.StartCm});
        }
        const Module::FRigidPlacement Placement{{Members.GetData(),size_t(Members.Num())},Rotation,R.Grip,Scene,Grid};
        FVector Offset;
        if (Box)
        {
            const auto Fit = Placement.OnFace(Anchor,Hit.ImpactPoint,Hit.ImpactNormal,Offset,Match);
            if (Fit!=EPlacement::Ready) return Fit;
        }
        else
        {
            FPiece Reference;
            const auto Seat = Placement.OnGround(Hit,Fitted,0,Reference,Offset,Match);
            if (Seat!=EPlacement::Ready) return Seat;
            Anchor = {};
            Anchor.Kind = EPart::Module;
            Anchor.Floor = Reference.Floor;
        }
        for (int32 I = 0; I < Fitted.Num(); ++I)
            if (!Module::SetCenter(Fitted[I],FromAxes(Members[I].pose.center)+Offset)) return EPlacement::Limit;
        R.ExpectedFloor = Anchor.Floor.GetLocation();
        R.LocalCm = Fitted[0].LocalCm;
        return EPlacement::Ready;
    }
}
