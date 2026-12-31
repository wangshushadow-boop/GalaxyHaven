#pragma once

#include "CoreMinimal.h"
#include "ReferenceSkeleton.h"

namespace GH::Animation
{
    // 保留输入姿势的骨长。工具握持和全身动作分别决定弯曲方向与伸展余量。
    struct FLimbTurns { FQuat Root, Joint; };

    inline FLimbTurns BendLimb(const FTransform& Root, const FTransform& Joint, const FTransform& Tip,
        FVector Direction, FVector Bend, double Distance, double Margin)
    {
        const FVector Upper = Joint.GetLocation() - Root.GetLocation();
        const FVector Lower = Tip.GetLocation() - Joint.GetLocation();
        const double A = Upper.Size(), B = Lower.Size();
        const double D = FMath::Clamp(Distance,FMath::Abs(A-B)+.1,A+B-Margin);
        const double Along = (A*A-B*B+D*D)/(2.*D);
        const FVector Mid = Direction*Along + Bend*FMath::Sqrt(FMath::Max(0.,A*A-Along*Along));
        const FQuat Swing = FQuat::FindBetweenVectors(Upper,Mid);
        const FQuat Fold = FQuat::FindBetweenVectors(Swing.RotateVector(Lower),Direction*D-Mid);
        return {Swing*Root.GetRotation(),Fold*Swing*Joint.GetRotation()};
    }

    // 按给定姿势的骨长解两段关节，目标和弯曲方向均使用组件空间。
    struct FLimb
    {
        int32 First, Middle, End;
        FVector Target, Pole;
        FQuat MiddleTurn = FQuat::Identity;
        FQuat EndTurn = FQuat::Identity;

        static FLimb Arm(const FReferenceSkeleton& Bones, bool bLeft, FVector Goal, FVector Bend)
        {
            return {Bones.FindBoneIndex(bLeft ? TEXT("upperarm_l") : TEXT("upperarm_r")),
                Bones.FindBoneIndex(bLeft ? TEXT("lowerarm_l") : TEXT("lowerarm_r")),
                Bones.FindBoneIndex(bLeft ? TEXT("hand_l") : TEXT("hand_r")),Goal,Bend};
        }

        static FLimb Leg(const FReferenceSkeleton& Bones, bool bLeft, FVector Goal, FVector Bend)
        {
            return {Bones.FindBoneIndex(bLeft ? TEXT("thigh_l") : TEXT("thigh_r")),
                Bones.FindBoneIndex(bLeft ? TEXT("calf_l") : TEXT("calf_r")),
                Bones.FindBoneIndex(bLeft ? TEXT("foot_l") : TEXT("foot_r")),Goal,Bend};
        }

        bool Connected(const FReferenceSkeleton& Bones, int32 MinIndex = 1) const
        {
            return First >= MinIndex && Middle >= MinIndex && End >= MinIndex &&
                Bones.GetParentIndex(Middle) == First && Bones.GetParentIndex(End) == Middle;
        }

        void Solve(FTransform& Root, const TArray<FTransform>& Ref)
        {
            const FTransform Joint = Ref[Middle] * Root;
            Solve(Root,Joint,Ref[End]*Joint);
        }

        void Solve(FTransform& Root, const FTransform& Joint, const FTransform& Tip)
        {
            const FVector Upper = Joint.GetLocation() - Root.GetLocation();
            const FVector Offset = Target - Root.GetLocation();
            const FVector Direction = Offset.GetSafeNormal(UE_SMALL_NUMBER,Upper.GetSafeNormal());
            FVector Bend = FVector::VectorPlaneProject(Pole,Direction);
            if (!Bend.Normalize())
            {
                const FVector Side = FMath::Abs(Direction.Y) < .9 ? FVector::RightVector : FVector::UpVector;
                Bend = FVector::VectorPlaneProject(Side,Direction).GetSafeNormal();
            }
            const auto Turns = BendLimb(Root,Joint,Tip,Direction,Bend,Offset.Size(),.1);
            Root.SetRotation(Turns.Root.GetNormalized());
            MiddleTurn = Turns.Joint.GetNormalized();
            if (EndTurn == FQuat::Identity) EndTurn = Tip.GetRotation();
        }
    };

    // 攀爬和骑乘都从参考姿势重建全身，消除原步态的根部起伏。
    inline bool ApplyFixedPose(const FReferenceSkeleton& Bones, TArray<FTransform>& Pose,
        FLimb (&Limbs)[4], FVector Center, double Lean, double Look)
    {
        const int32 Pelvis = Bones.FindBoneIndex(TEXT("pelvis"));
        const int32 Spine = Bones.FindBoneIndex(TEXT("spine_01"));
        const int32 Neck = Bones.FindBoneIndex(TEXT("neck_01"));
        if (Pose.Num() != Bones.GetNum() || Pelvis < 0 || Spine < 0 || Neck < 0) return false;
        for (const auto& Limb : Limbs)
            if (!Limb.Connected(Bones,0)) return false;

        const auto& Ref = Bones.GetRefBonePose();
        for (int32 I = 1; I < Pose.Num(); ++I)
        {
            auto& Bone = Pose[I];
            Bone = Ref[I] * Pose[Bones.GetParentIndex(I)];
            if (I == Pelvis) Bone.SetLocation(Center);
            else if (I == Spine || I == Neck)
                Bone.SetRotation(FQuat(FVector::ForwardVector,I == Spine ? Lean : Look) * Bone.GetRotation());
            for (auto& Limb : Limbs)
            {
                if (I == Limb.First) Limb.Solve(Bone,Ref);
                else if (I == Limb.Middle) Bone.SetRotation(Limb.MiddleTurn);
                else if (I == Limb.End) Bone.SetRotation(Limb.EndTurn);
            }
        }
        return true;
    }
}
