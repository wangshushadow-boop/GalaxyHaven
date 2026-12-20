#include "Planet/GHSwordContact.h"
#include "Animation/GHLimb.h"
#include "Animation/AnimInstance.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Planet/GHPlanetCharacter.h"

namespace GH::Planet
{
    namespace
    {
        // 网格的 Z 轴沿星球当地法线，左右脚可能分别踩在坡地和建筑上。
        bool FloorAt(const USkeletalMeshComponent& Mesh, const FVector& Point, double& Height, FVector& Normal)
        {
            const auto& ToWorld = Mesh.GetComponentTransform();
            const FVector Ground = ToWorld.TransformPosition(FVector(Point.X,Point.Y,0));
            const FVector Up = ToWorld.GetUnitAxis(EAxis::Z);
            FHitResult Hit;
            if (!Mesh.GetWorld()->LineTraceSingleByChannel(Hit,Ground+Up*65.,Ground-Up*55.,ECC_Visibility,
                FCollisionQueryParams(SCENE_QUERY_STAT(SwordFloor),true,Mesh.GetOwner())) ||
                Cast<APawn>(Hit.GetActor()) || Hit.ImpactNormal.Dot(Up) < .48) return false;
            Height = ToWorld.InverseTransformPosition(Hit.ImpactPoint).Z;
            Normal = ToWorld.InverseTransformVectorNoScale(Hit.ImpactNormal);
            return true;
        }
    }

    void FSwordContact::Cache(USkeletalMesh& Mesh)
    {
        Asset = &Mesh;
        bValid = false;
        const auto& Bones = Mesh.GetRefSkeleton();
        const auto& Ref = Bones.GetRefBonePose();
        Pelvis = Bones.FindBoneIndex(TEXT("pelvis"));
        Spine = Bones.FindBoneIndex(TEXT("spine_03"));
        Chest = Bones.FindBoneIndex(TEXT("spine_05"));
        Head = Bones.FindBoneIndex(TEXT("head"));
        Hand = Bones.FindBoneIndex(TEXT("hand_r"));
        Elbow = Bones.FindBoneIndex(TEXT("lowerarm_r"));
        LeftHand = Bones.FindBoneIndex(TEXT("hand_l"));
        LeftElbow = Bones.FindBoneIndex(TEXT("lowerarm_l"));
        if (Pelvis <= 0 || Spine <= 0 || Chest <= 0 || Head <= 0 || Hand <= 0 || Elbow <= 0 ||
            LeftHand <= 0 || LeftElbow <= 0 || Bones.GetParentIndex(Hand) != Elbow ||
            Bones.GetParentIndex(Elbow) <= 0) return;
        for (int32 I = 0; I < 2; ++I)
        {
            auto& Leg = Feet[I];
            Leg.Ankle = Bones.FindBoneIndex(I ? TEXT("foot_r") : TEXT("foot_l"));
            const int32 Ball = Bones.FindBoneIndex(I ? TEXT("ball_r") : TEXT("ball_l"));
            if (Leg.Ankle <= 0 || Ball <= 0 || Bones.GetParentIndex(Ball) != Leg.Ankle) return;
            Leg.Knee = Bones.GetParentIndex(Leg.Ankle);
            if (Leg.Knee <= 0) return;
            Leg.Thigh = Bones.GetParentIndex(Leg.Knee);
            if (Leg.Thigh <= 0 || Bones.GetParentIndex(Leg.Thigh) != Pelvis) return;
            const FTransform Foot = Ref[Leg.Ankle]*Ref[Leg.Knee]*Ref[Leg.Thigh]*Ref[Pelvis];
            const FVector Front = (Ref[Ball]*Foot).GetLocation();
            const FVector Along = (Front-Foot.GetLocation()).GetSafeNormal2D();
            const FVector Back = Foot.GetLocation()-Along*4.;
            Leg.Heel = Foot.InverseTransformPosition(FVector(Back.X,Back.Y,0));
            Leg.Toe = Foot.InverseTransformPosition(FVector(Front.X,Front.Y,0)+Along*3.);
        }
        bValid = true;
    }

    void FSwordContact::Apply(USkeletalMeshComponent& Mesh, TArray<FTransform>& Pose,
        const Animation::FPoseInput& Input, const Animation::FPosePlan& Plan)
    {
        using namespace GH::Animation;
        if (Input.Item != EGHHeldItem::Sword || Plan.Base != EBase::Travel || Plan.Upper == EUpper::Gesture ||
            Input.Action.Frame.Motion == EGHMotion::Dash)
        {
            Life = INDEX_NONE;
            return;
        }
        auto* Body = Mesh.GetSkeletalMeshAsset();
        auto* Anim = Mesh.GetAnimInstance();
        auto* Pawn = Cast<AGHPlanetCharacter>(Mesh.GetOwner());
        if (!Body || !Anim || !Pawn || Body->GetRefSkeleton().GetNum() != Pose.Num()) return;
        if (Asset.Get() != Body)
        {
            Life = INDEX_NONE;
            Cache(*Body);
        }
        const auto& Required = Anim->GetRequiredBones();
        if (!bValid || !Required.IsValid() || !Required.Contains(Hand) || !Required.Contains(LeftHand) ||
            !Required.Contains(Head) || !Required.Contains(Feet[0].Ankle) || !Required.Contains(Feet[1].Ankle))
        {
            Life = INDEX_NONE;
            return;
        }
        const bool Grounded = Pawn->GetCharacterMovement()->IsMovingOnGround();
        if (!Grounded || Life != Input.Action.Life)
            HipLift = Feet[0].Lift = Feet[1].Lift = 0.;
        Life = Input.Action.Life;
        if (Grounded) FitFeet(Mesh,Pose,Input.Delta);
        ClearBlade(Mesh,Pose);
    }

    void FSwordContact::FitFeet(USkeletalMeshComponent& Mesh, TArray<FTransform>& Pose, float Delta)
    {
        struct FSupport
        {
            double Plant = 0., Height = 0., Clearance = -100.;
            FQuat Tilt = FQuat::Identity;
        };
        FSupport Support[2];
        double Sum = 0., Weight = 0., HipLimit = 22.;
        for (int32 I = 0; I < 2; ++I)
        {
            auto& Leg = Feet[I];
            const auto& Ankle = Pose[Leg.Ankle];
            const FVector Heel = Ankle.TransformPosition(Leg.Heel);
            const FVector Toe = Ankle.TransformPosition(Leg.Toe);
            // 先看原动作中脚底离平地的距离。抬膝、腾空时只防穿地，不强拉脚掌着地。
            auto& Foot = Support[I];
            const double Low = FMath::Min(Heel.Z,Toe.Z);
            if (Low > 60.) { Leg.Lift = 0.; continue; }
            double BackZ = 0., FrontZ = 0.;
            FVector BackNormal = FVector::ZeroVector, FrontNormal = FVector::ZeroVector;
            const bool Back = FloorAt(Mesh,Heel,BackZ,BackNormal);
            const bool Front = FloorAt(Mesh,Toe,FrontZ,FrontNormal);
            if (!Back && !Front) { Leg.Lift = 0.; continue; }
            Foot.Plant = 1.-FMath::SmoothStep(3.,15.,Low);
            const FVector Normal = (BackNormal+FrontNormal).GetSafeNormal();
            const FQuat Tilt = FQuat::FindBetweenNormals(FVector::UpVector,Normal);
            Foot.Tilt = FQuat::Slerp(FQuat::Identity,Tilt,Foot.Plant*.8);
            const auto Bottom = [&](const FVector& P)
            {
                return Ankle.GetLocation().Z + Foot.Tilt.RotateVector(P-Ankle.GetLocation()).Z;
            };
            const double Gap = FMath::Max(Back ? BackZ-Bottom(Heel) : -100., Front ? FrontZ-Bottom(Toe) : -100.)+.65;
            const double Need = FMath::Clamp(Gap,-32.,55.);
            // 上坡立即抬脚，落脚逐渐放下。台阶边沿以鞋底较高的接触点为准。
            Leg.Lift = FMath::Max(Need,FMath::FInterpTo(Leg.Lift,Need,Delta,24.));
            Foot.Height = Leg.Lift;
            Foot.Clearance = Need;
            Sum += Foot.Plant*Foot.Height;
            Weight += Foot.Plant;
            const FVector Hip = Pose[Leg.Thigh].GetLocation();
            const FVector Knee = Pose[Leg.Knee].GetLocation();
            const FVector Span = Ankle.GetLocation()-Hip;
            const double Length = (Knee-Hip).Size()+(Ankle.GetLocation()-Knee).Size()-.2;
            const double Reach = FMath::Sqrt(FMath::Max(0.,Length*Length-Span.SizeSquared2D()));
            HipLimit = FMath::Min(HipLimit,FMath::Lerp(22.,Span.Z+Foot.Height+Reach,Foot.Plant));
        }
        const double Desired = FMath::Clamp(FMath::Min(.8*Sum/FMath::Max(1.,Weight),HipLimit),-24.,22.);
        HipLift = FMath::FInterpTo(HipLift,Desired,Delta,16.);
        const FVector Lift(0,0,HipLift);
        const auto& Bones = Mesh.GetSkeletalMeshAsset()->GetRefSkeleton();
        const TArray<FTransform,TInlineAllocator<192>> Base(Pose);
        for (int32 I = Pelvis; I < Pose.Num(); ++I)
            if (I == Pelvis || Bones.BoneIsChildOf(I,Pelvis)) Pose[I].AddToTranslation(Lift);
        for (int32 I = 0; I < 2; ++I)
        {
            const auto& Leg = Feet[I];
            const auto& Foot = Support[I];
            const double Z = FMath::Max(Foot.Clearance,FMath::Lerp(HipLift,Foot.Height,Foot.Plant));
            if (Foot.Plant == 0. && Z <= HipLift) continue;
            const FVector Goal = Base[Leg.Ankle].GetLocation()+FVector(0,0,Z);
            auto& Hip = Pose[Leg.Thigh];
            const auto& Knee = Pose[Leg.Knee];
            const FVector Original = (Pose[Leg.Ankle].GetLocation()-Hip.GetLocation()).GetSafeNormal();
            const FVector Bend = FVector::VectorPlaneProject(Knee.GetLocation()-Hip.GetLocation(),Original);
            const FVector Pole = Bend.GetSafeNormal(.01,FVector::RightVector);
            Animation::FLimb Chain{Leg.Thigh,Leg.Knee,Leg.Ankle,Goal,Pole};
            Chain.Solve(Hip,Knee,Pose[Leg.Ankle]);
            for (int32 J = Leg.Thigh+1; J < Pose.Num(); ++J)
            {
                if (!Bones.BoneIsChildOf(J,Leg.Thigh)) continue;
                const int32 Parent = Bones.GetParentIndex(J);
                Pose[J] = Base[J].GetRelativeTransform(Base[Parent])*Pose[Parent];
                if (J == Leg.Knee) Pose[J].SetRotation(Chain.MiddleTurn);
                if (J == Leg.Ankle) Pose[J].SetRotation(Foot.Tilt*Base[J].GetRotation());
            }
        }
    }

    void FSwordContact::ClearBlade(USkeletalMeshComponent& Mesh, TArray<FTransform>& Pose) const
    {
        const auto* Pawn = CastChecked<AGHPlanetCharacter>(Mesh.GetOwner());
        const auto* Model = Pawn->FindComponentByTag<UMeshComponent>(TEXT("KnightSword"));
        if (!Model || !Model->IsVisible()) return;
        const auto* Sword = Cast<UStaticMeshComponent>(Model);
        const UStaticMesh* Shape = Sword ? Sword->GetStaticMesh().Get() : nullptr;
        const FTransform Grip = Model->GetRelativeTransform();
        const auto& Bones = Mesh.GetSkeletalMeshAsset()->GetRefSkeleton();
        const FVector Edge = Grip.TransformPosition(FVector(0,0,-9.));
        const FVector Tip = Grip.TransformPosition(FVector(0,0,Shape ? Shape->GetBoundingBox().Min.Z : -94.));
        const int32 Shoulder = Bones.GetParentIndex(Elbow);
        const auto At = [&](int32 Index) { return Pose[Index].GetLocation(); };
        const FVector Outside = (At(Shoulder)-At(Chest)).GetSafeNormal(.01,-FVector::ForwardVector);

        // 身体包围体跟随本帧的实际转体和抬腿。半径包含剑刃厚度和衣物余量。
        struct FGuard { FVector A, B; double Radius; };
        TArray<FGuard,TInlineAllocator<8>> Guards;
        Guards.Add({At(Pelvis),At(Chest),18.});
        Guards.Add({At(Chest),At(Head),13.});
        Guards.Add({At(LeftElbow),At(LeftHand),9.});
        for (const auto& Leg : Feet)
        {
            Guards.Add({At(Leg.Thigh),At(Leg.Knee),11.});
            Guards.Add({At(Leg.Knee),At(Leg.Ankle),9.});
        }
        if (Pawn->Hands().Appearance() & (1 << 5))
        {
            const auto& Ref = Bones.GetRefBonePose();
            FTransform Bind = Ref[Spine];
            for (int32 Parent = Bones.GetParentIndex(Spine); Parent >= 0; Parent = Bones.GetParentIndex(Parent))
                Bind *= Ref[Parent];
            const FQuat Turn = Pose[Spine].GetRotation()*Bind.GetRotation().Inverse();
            const FVector Pack = At(Spine)+Turn.RotateVector(FVector(0,-13,3));
            Guards.Add({Pack-Turn.GetAxisZ()*10.,Pack+Turn.GetAxisZ()*10.,16.});
        }

        // 握点过近时先让肘腕带着护手外移，不拉长前臂，也不移动武器插槽。
        const FVector Hilt = Pose[Hand].TransformPosition(Grip.GetLocation());
        FVector Shift = FVector::ZeroVector;
        for (const auto& Part : Guards)
        {
            const FVector P = Hilt+Shift;
            const FVector Away = P-FMath::ClosestPointOnSegment(P,Part.A,Part.B);
            const double Depth = Part.Radius+3.-Away.Size();
            if (Depth > 0.) Shift += Away.GetSafeNormal(.01,Outside)*Depth;
        }
        if (!Shift.IsNearlyZero(.1))
        {
            const TArray<FTransform,TInlineAllocator<192>> Base(Pose);
            const FVector Pole = At(Elbow)-At(Shoulder);
            Animation::FLimb Arm{Shoulder,Elbow,Hand,At(Hand)+Shift.GetClampedToMaxSize(12.),Pole};
            Arm.Solve(Pose[Shoulder],Base[Elbow],Base[Hand]);
            for (int32 I = Shoulder+1; I < Pose.Num(); ++I)
            {
                if (!Bones.BoneIsChildOf(I,Shoulder)) continue;
                const int32 Parent = Bones.GetParentIndex(I);
                Pose[I] = Base[I].GetRelativeTransform(Base[Parent])*Pose[Parent];
                if (I == Elbow) Pose[I].SetRotation(Arm.MiddleTurn);
                if (I == Hand) Pose[I].SetRotation(Base[Hand].GetRotation());
            }
        }

        // 刃口近身时绕手腕向外让开。分两遍处理同时靠近腿和躯干的情况。
        const FVector Wrist = At(Hand);
        const FVector BaseEdge = Pose[Hand].TransformVector(Edge);
        const FVector BaseTip = Pose[Hand].TransformVector(Tip);
        FQuat Adjust = FQuat::Identity;
        for (int32 Pass = 0; Pass < 2; ++Pass)
        {
            for (const auto& Part : Guards)
            {
                const FVector Start = Wrist+Adjust.RotateVector(BaseEdge);
                const FVector End = Wrist+Adjust.RotateVector(BaseTip);
                FVector Blade, Body;
                FMath::SegmentDistToSegmentSafe(Start,End,Part.A,Part.B,Blade,Body);
                const FVector Away = Blade-Body;
                const double Depth = Part.Radius-Away.Size();
                if (Depth <= 0.) continue;
                const FVector Ray = Blade-Wrist;
                const FVector Dir = Ray.GetSafeNormal();
                const FVector Escape = FVector::VectorPlaneProject(Away,Dir).GetSafeNormal(.01,
                    FVector::VectorPlaneProject(Outside,Dir).GetSafeNormal());
                const FQuat Turn = FQuat::FindBetweenVectors(Ray,Ray+Escape*Depth);
                Adjust = (Turn*Adjust).GetNormalized();
            }
        }
        // 限制近身避让角度，避免刃口从一侧切到另一侧时手腕翻转。
        const double Limit = FMath::DegreesToRadians(34.);
        const double Angle = Adjust.AngularDistance(FQuat::Identity);
        if (Angle > Limit) Adjust = FQuat::Slerp(FQuat::Identity,Adjust,Limit/Angle);
        // 长短剑共用模型但缩放不同。按真实剑身中段、剑尖测地，向上让出刃口余量。
        const auto Raise = [&](double Along)
        {
            const FVector Ray = Adjust.RotateVector(FMath::Lerp(BaseEdge,BaseTip,Along));
            const FVector P = Wrist+Ray;
            double Ground;
            FVector Normal;
            if (P.Z > 68. || !FloorAt(Mesh,P,Ground,Normal) || P.Z >= Ground+3.) return false;
            const double Length = Ray.Size();
            const double Z = FMath::Clamp(Ground+3.-Wrist.Z,-Length,Length);
            const FVector Horizontal = Ray.GetSafeNormal2D(.01,FVector::RightVector);
            const FVector Raised = Horizontal*FMath::Sqrt(FMath::Max(0.,Length*Length-Z*Z))+FVector(0,0,Z);
            Adjust = (FQuat::FindBetweenVectors(Ray,Raised)*Adjust).GetNormalized();
            return true;
        };
        Raise(.5);
        if (Raise(1.)) Raise(1.); // 抬剑后剑尖的水平投影也变了，坡地再查一次。
        if (Adjust.IsIdentity()) return;
        for (int32 I = Hand; I < Pose.Num(); ++I)
        {
            if (I != Hand && !Bones.BoneIsChildOf(I,Hand)) continue;
            Pose[I].SetLocation(Wrist+Adjust.RotateVector(At(I)-Wrist));
            Pose[I].SetRotation((Adjust*Pose[I].GetRotation()).GetNormalized());
        }
    }
}
