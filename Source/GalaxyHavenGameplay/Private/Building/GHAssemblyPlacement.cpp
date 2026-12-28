#include "Building/GHBlueprintInternal.h"
#include "Building/GHBlueprintLayout.h"
#include "Building/GHModuleGround.h"
#include "Building/GHModulePlacement.h"
#include "Building/GHRigidPlacement.h"
#include "Building/GHPartShape.h"

namespace GH::Building::Blueprint
{
    EPlacement FitAssembly(TConstArrayView<FPiece> Scene,const FHitResult& Hit,
        const FPlacement& Source,FGHBuildRequest& R,FPiece& Anchor,TArray<FPiece>& Fitted,
        FVector& Contact, const FBuildingGrid* Grid)
    {
        if ((!Source.Layout && !Source.Design.CanPlace()) || R.Turns>=24 || !R.Twist.IsNormalized()) return EPlacement::Invalid;
        const auto* Box = Cast<UGHBuildingBox>(Hit.GetComponent());
        if (Box)
        {
            if (!Scene.IsValidIndex(Box->PieceIndex)) return EPlacement::Stale;
            Anchor = Scene[Box->PieceIndex];
            if (!Anchor.Fixed() || !Anchor.Owns(Box)) return EPlacement::Stale;
            R.TargetId = Anchor.Id;
            // 对整组施加一次接面旋转。回传预览所见的基准，手动翻面从这里开始。
            R.Twist = Module::FaceTwist(Anchor,R.Turns,R.Twist,R.bFreeAlign,R.bManualRotation);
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
        const std::span<const gametools::building::PoseMember> Held(Members.GetData(),size_t(Members.Num()));
        FVector Offset;
        if (Box)
        {
            const auto Fit = Module::AlignFace(Anchor,Hit.ImpactPoint,Hit.ImpactNormal,Held,
                R.FaceOffset,R.bFreeAlign,Offset,Contact);
            if (Fit!=EPlacement::Ready) return Fit;
        }
        else
        {
            // 地表上选择最贴近命中面的实体。同高时优先靠近组合中心，翻转后仍绕落点放置。
            const auto Normal = Module::GravityFrame(Hit.ImpactPoint).UnrotateVector(Hit.ImpactNormal);
            const auto Index = gametools::building::support_member(Held,Axes(Normal.GetSafeNormal()),Module::ContactToleranceCm);
            if (!Index) return EPlacement::Invalid;
            const int32 Pivot = int32(*Index);
            auto Reference = Fitted[Pivot];
            Reference.Id = Scene.Num() ? Scene.Last().Id+1 : 1;
            const auto Seat = Module::Ground(Hit,0,Reference,Reference.Twist);
            if (Seat!=EPlacement::Ready) return Seat;
            if (!R.bFreeAlign) Module::AlignGround(Scene,Reference,&Hit,Grid);
            Module::OffsetOnSurface(Reference,R.FaceOffset);
            Anchor = {};
            Anchor.Kind = EPart::Module;
            Anchor.Floor = Reference.Floor;
            Contact = Anchor.Floor.GetLocation();
            Offset = FVector(Reference.LocalCm)+Reference.SubCm-FromAxes(Held[*Index].pose.center);
        }
        for (int32 I = 0; I < Fitted.Num(); ++I)
            if (!Module::SetCenter(Fitted[I],FromAxes(Members[I].pose.center)+Offset)) return EPlacement::Limit;
        R.ExpectedFloor = Anchor.Floor.GetLocation();
        R.LocalCm = Fitted[0].LocalCm;
        return EPlacement::Ready;
    }
}
