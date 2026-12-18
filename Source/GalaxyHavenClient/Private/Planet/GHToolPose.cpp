#include "Planet/GHExplorerSuit.h"
#include "Planet/GHPlanetCharacter.h"
#include "Components/DynamicMeshComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"

namespace GH::Planet
{
    // Quinn 右手食指沿 -X，拇指侧朝 +Z，掌心向 +Y。长柄斜穿掌心，枪和钻机垂直握持。
    FTransform FExplorerSuit::Grip(EGHHeldItem Item)
    {
        const double A = FMath::DegreesToRadians(Item == EGHHeldItem::Pickaxe ? 39. :
            Item == EGHHeldItem::Shovel ? 32. : 0.);
        const FVector X(-FMath::Cos(A),0,FMath::Sin(A));
        return FTransform(FRotationMatrix::MakeFromXY(X,-FVector::RightVector).ToQuat(),FVector(-8,3,0));
    }

    namespace
    {
        // 握点相对于肩线中心，依次为向前、向右、向上（厘米）。角度使用当地水平面。
        struct FStroke
        {
            FVector Point;
            double Pitch;
            double Lean;
            double Twist;
            double Weight;
        };

        FStroke SampleStroke(EGHHeldItem Item, double T, double Elevation)
        {
            const auto Ease = [T](double A, double B) { return FMath::SmoothStep(A,B,T); };
            switch (Item)
            {
            case EGHHeldItem::Pickaxe:
            {
                // 右肩蓄力，镐头加速下落，触底后短暂回弹。
                const double Raise = Ease(0.,.33), Down = Ease(.34,.57), Bounce = Ease(.57,.70);
                return {{25.-14.*Raise+32.*Down-8.*Bounce, 22.-12.*Down, -8.+39.*Raise-53.*Down+8.*Bounce},
                    43.+77.*Raise-122.*Down+15.*Bounce+Elevation*.38, -7.*Raise+32.*Down-14.*Bounce,
                    22.*Raise-43.*Down+10.*Bounce, Ease(0.,.26)*(1.-Ease(.69,1.))};
            }
            case EGHHeldItem::Shovel:
            {
                // 压铲、回收、扬土，左手沿长柄前段托举。
                const double Scoop = Ease(.12,.38), Lift = Ease(.38,.59), Toss = Ease(.57,.76);
                return {{20.+10.*Scoop-14.*Lift+17.*Toss, 16.+6.*Lift-14.*Toss, -18.-16.*Scoop+16.*Lift+20.*Toss},
                    -18.-18.*Scoop+28.*Lift+33.*Toss+Elevation*.23, 9.+22.*Scoop-22.*Lift-10.*Toss,
                    14.*Scoop-31.*Toss, Ease(0.,.20)*(1.-Ease(.75,1.))};
            }
            case EGHHeldItem::Drill:
            {
                const double Drive = Ease(.12,.31)*(1.-Ease(.72,.88));
                const double Shake = FMath::Sin(T*2.*UE_PI*17.)*Drive;
                return {{21.+13.*Drive+1.1*Shake, 10., -12.+7.*Drive+.55*Shake+Elevation*.32},
                    Elevation+1.6*Shake, 6.+11.*Drive, -9., Ease(0.,.18)*(1.-Ease(.81,1.))};
            }
            default:
            {
                // 短促后坐和较慢回正，枪口抬升与双臂回缩共用一次脉冲。
                const double Kick = Ease(.21,.31)*(1.-Ease(.31,.63));
                return {{47.-12.*Kick, 7., 1.+6.*Kick+Elevation*.56}, Elevation+19.*Kick,
                    6.-11.*Kick, -12., Ease(0.,.21)*(1.-Ease(.67,1.))};
            }
            }
        }

        // 沿掌心方向逐节握拢，保留动画原有的手指张角。手腕和工具插槽都不移动。
        void CloseGrip(const FReferenceSkeleton& Bones, TArray<FTransform>& Pose, bool bGun)
        {
            const int32 Hand = Bones.FindBoneIndex(TEXT("hand_r"));
            if (Hand == INDEX_NONE) return;
            const FVector Axis = Pose[Hand].GetRotation().GetAxisZ();
            static const FName Tips[] = {TEXT("index_03_r"),TEXT("middle_03_r"),TEXT("ring_03_r"),TEXT("pinky_03_r")};
            for (int32 I = 0; I < UE_ARRAY_COUNT(Tips); ++I)
            {
                const int32 Last = Bones.FindBoneIndex(Tips[I]);
                if (Last == INDEX_NONE) continue;
                const int32 Mid = Bones.GetParentIndex(Last);
                const int32 First = Bones.GetParentIndex(Mid);
                const double Strength = I == 0 && bGun ? .35 : 1.;
                const FTransform TipLocal = Pose[Last].GetRelativeTransform(Pose[Mid]);
                const FTransform MidLocal = Pose[Mid].GetRelativeTransform(Pose[First]);
                const auto Curl = [&](int32 Id, double Degrees)
                {
                    Pose[Id].SetRotation(FQuat(Axis,-FMath::DegreesToRadians(Degrees*Strength))*Pose[Id].GetRotation());
                };
                Curl(First,32.);
                Pose[Mid] = MidLocal * Pose[First];
                Curl(Mid,42.);
                Pose[Last] = TipLocal * Pose[Mid];
                Curl(Last,18.);
            }
        }

        struct FArm
        {
            int32 Upper, Lower, Hand;
            FQuat UpperRot, LowerRot, HandRot;

            // 用当前步态的骨长解两段手臂，肘部向身体外侧弯曲，超出臂展时只限制目标。
            void Solve(TConstArrayView<FTransform> Pose, const FTransform& Shoulder, FVector Wrist, FVector Pole)
            {
                const FVector Origin = Shoulder.GetLocation();
                const FVector UpperAxis = Pose[Lower].GetLocation() - Pose[Upper].GetLocation();
                const FVector LowerAxis = Pose[Hand].GetLocation() - Pose[Lower].GetLocation();
                const double A = UpperAxis.Size(), B = LowerAxis.Size();
                const FVector Dir = (Wrist-Origin).GetSafeNormal();
                const double D = FMath::Clamp((Wrist-Origin).Size(),FMath::Abs(A-B)+.1,A+B-.35);
                const double Along = (A*A-B*B+D*D)/(2.*D);
                const FVector Bend = FVector::VectorPlaneProject(Pole,Dir).GetSafeNormal();
                const FVector Elbow = Dir*Along + Bend*FMath::Sqrt(FMath::Max(0.,A*A-Along*Along));
                const FQuat UpperSwing = FQuat::FindBetweenVectors(UpperAxis,Elbow);
                UpperRot = UpperSwing * Pose[Upper].GetRotation();
                const FQuat LowerSwing = FQuat::FindBetweenVectors(UpperSwing.RotateVector(LowerAxis),Dir*D-Elbow);
                LowerRot = LowerSwing * UpperSwing * Pose[Lower].GetRotation();
            }
        };
    }

    void FExplorerSuit::AnimateEquipment(USkeletalMeshComponent& Mesh, TArray<FTransform>& Pose, bool bAuthored)
    {
        auto* Pawn = Cast<AGHPlanetCharacter>(Mesh.GetOwner());
        float Phase;
        FVector Target;
        if (!Pawn || Pawn->HeldItem() == EGHHeldItem::Empty || !Mesh.GetSkeletalMeshAsset()) return;
        const auto& Bones = Mesh.GetSkeletalMeshAsset()->GetRefSkeleton();
        if (Pose.Num() != Bones.GetNum()) return;
        const auto Item = Pawn->HeldItem();
        CloseGrip(Bones,Pose,Item == EGHHeldItem::BlockGun);
        if (bAuthored || !Pawn->Hands().GetUse(Phase,Target) || Pawn->GetTraversal() != EGHTraversal::None) return;
        const int32 Spine = Mesh.GetBoneIndex(TEXT("spine_03"));
        const int32 Chest = Mesh.GetBoneIndex(TEXT("spine_05"));
        const int32 Neck = Mesh.GetBoneIndex(TEXT("neck_01"));
        FArm Right{Mesh.GetBoneIndex(TEXT("upperarm_r")),Mesh.GetBoneIndex(TEXT("lowerarm_r")),Mesh.GetBoneIndex(TEXT("hand_r"))};
        FArm Left{Mesh.GetBoneIndex(TEXT("upperarm_l")),Mesh.GetBoneIndex(TEXT("lowerarm_l")),Mesh.GetBoneIndex(TEXT("hand_l"))};
        if (Spine < 0 || Chest < 0 || Neck < 0 || Right.Upper < 0 || Right.Lower < 0 || Right.Hand < 0 ||
            Left.Upper < 0 || Left.Lower < 0 || Left.Hand < 0) return;
        const FVector Center = Pose[Chest].GetLocation();
        const FVector Aim = Mesh.GetComponentTransform().InverseTransformPosition(Target) - Center;
        const double Elevation = FMath::Clamp(FMath::RadiansToDegrees(FMath::Atan2(Aim.Z,Aim.Size2D())),-50.,40.);
        const double Yaw = FMath::Clamp(FMath::Atan2(-Aim.X,Aim.Y),-1.12,1.12);
        const FVector Up = FVector::UpVector;
        const FVector Forward = FQuat(Up,Yaw).RotateVector(FVector::RightVector);
        const FVector Side = Up ^ Forward;
        const FStroke Key = SampleStroke(Item,Phase,Elevation);
        const bool bPick = Item == EGHHeldItem::Pickaxe;
        const bool bShovel = Item == EGHHeldItem::Shovel;
        const bool bDrill = Item == EGHHeldItem::Drill;
        const double W = Key.Weight;
        const FVector Palm = Center + Forward*Key.Point.X + Side*Key.Point.Y + Up*Key.Point.Z;
        const double Pitch = FMath::DegreesToRadians(Key.Pitch);
        const FVector Facing = FQuat(Up,bShovel ? -.40 : -.08).RotateVector(Forward);
        const FVector Axis = Facing*FMath::Cos(Pitch) + Up*FMath::Sin(Pitch);
        const FQuat Tool = FRotationMatrix::MakeFromXY(Axis,Up ^ Facing).ToQuat();
        const FTransform Handle = Grip(Item);
        Right.HandRot = Tool * Handle.GetRotation().Inverse();
        const FVector RightGoal = Palm - Right.HandRot.RotateVector(Handle.GetLocation());
        Left.HandRot = FRotationMatrix::MakeFromXY(Axis,-Tool.GetAxisZ()).ToQuat();
        const FVector Support = Palm + Axis*(bShovel ? 20. : bDrill ? 13. : 4.) - Side*(bShovel ? 0. : 4.);
        const FVector LeftGoal = bPick ? Center + Forward*(30.+Key.Point.Z*.35)-Side*25.-Up*22. :
            Support - Left.HandRot.RotateVector(FVector(8,-3,0));

        const FQuat Twist(Up,(Yaw*.79+FMath::DegreesToRadians(Key.Twist))*W);
        const FQuat Lean(Side,FMath::DegreesToRadians(Key.Lean)*W);
        const FQuat SpineTurn = Lean*Twist;
        // 逐级保留原动画的局部变换。只改躯干和双臂旋转，腿部、根、胶囊与命中射线保持原样。
        const TArray<FTransform,TInlineAllocator<192>> Base(Pose);
        for (int32 I = Spine; I < Pose.Num(); ++I)
        {
            const int32 Parent = Bones.GetParentIndex(I);
            if (I != Spine && Parent < Spine) continue;
            auto& Bone = Pose[I];
            Bone = Base[I].GetRelativeTransform(Base[Parent]) * Pose[Parent];
            if (I == Spine) Bone.SetRotation(SpineTurn * Bone.GetRotation());
            else if (I == Neck)
            {
                const FQuat Look = FQuat(Side,-FMath::DegreesToRadians(Elevation*.55)*W)*FQuat(Up,Yaw*W);
                Bone.SetRotation(Look * Base[I].GetRotation());
            }
            else
            {
                const bool bRight = I == Right.Upper || I == Right.Lower || I == Right.Hand;
                FArm& Arm = bRight ? Right : Left;
                if (I == Arm.Upper)
                {
                    const bool bLongHandle = bRight && (bPick || bShovel);
                    const FVector Pole = Side*(bRight ? .8 : -.8) - (bLongHandle ? Up*.4+Forward*.85 : Up+Forward*.4);
                    Arm.Solve(Base,Bone,bRight ? RightGoal : LeftGoal,Pole);
                    Bone.SetRotation(FQuat::Slerp(Bone.GetRotation(),Arm.UpperRot,W));
                }
                else if (I == Arm.Lower) Bone.SetRotation(FQuat::Slerp(Bone.GetRotation(),Arm.LowerRot,W));
                else if (I == Arm.Hand && (bRight || !bPick))
                    Bone.SetRotation(FQuat::Slerp(Bone.GetRotation(),Arm.HandRot,W));
            }
        }
        if (bDrill)
        {
            if (auto* Bit = Pawn->FindComponentByTag<UDynamicMeshComponent>(TEXT("DrillBit")))
                Bit->SetRelativeRotation(FQuat(FVector::ForwardVector, 12.*UE_PI*FMath::SmoothStep(.09, .89, double(Phase))));
        }
    }
}
