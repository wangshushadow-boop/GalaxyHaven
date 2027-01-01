#include "Building/GHBlueprintInternal.h"
#include "Building/GHBlueprintLayout.h"
#include "Building/GHRigidPlacement.h"
#include "Building/GHConstruction.h"
#include "Building/GHPartShape.h"

namespace GH::Building::Blueprint
{
    EPlacement FitAssembly(TConstArrayView<FPiece> Scene,const FHitResult& Hit,
        const FPlacement& Source,FGHBuildRequest& R,FPiece& Anchor,TArray<FPiece>& Fitted,
        Module::FPlacementSeats& Seats, const FBuildingGrid* Grid, const FQuat* Heading)
    {
        if ((!Source.Layout && !Source.Design.CanPlace()) || R.Turns>=Construction::TurnCount || !R.Twist.IsNormalized()) return EPlacement::Invalid;
        Module::FPlacementSurface Surface;
        const auto Result = Surface.Resolve(Scene,Grid,Hit,R,Heading);
        if (Result != EPlacement::Ready) return Result;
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
            P.Drill = Item.DesignShape();
            P.Id = Item.Id;
            P.FloorId = Item.FloorId;
            if (!Orient(P,Cached ? Cached->Pose : Item.Pose(),Rotation,Source.bMirror)) return EPlacement::Limit;
            // Orient 已将成员归入同一局部空间，直接沿用其中心和姿态。
            Members.Add({Module::ReadPose(FVector(P.LocalCm)+P.SubCm,P.Twist),
                Axes(Cached ? Cached->Half : P.Extent()),P.Spec.StartCm});
        }
        const Module::FPoseBoxes Boxes(Fitted,Members);
        const Module::FRigidPlacement Placement{{Members.GetData(),size_t(Members.Num())},Rotation,R.Grip,Scene,Grid};
        if (Surface.Host)
        {
            Anchor = *Surface.Host;
            return Placement.OnFace(Anchor,Hit.ImpactPoint,Hit.ImpactNormal,Seats);
        }
        FPiece Reference;
        Anchor.Kind = EPart::Module;
        return Placement.OnGround(Surface,Hit,Fitted,0,Reference,Seats);
    }
}
