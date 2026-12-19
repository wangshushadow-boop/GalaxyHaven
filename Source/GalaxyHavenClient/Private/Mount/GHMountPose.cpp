#include "Mount/GHMountView.h"
#include "Mount/GHMountComponent.h"
#include "Planet/GHPlanetCharacter.h"
#include "Components/DynamicMeshComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"

namespace GH::Mount
{
    namespace
    {
        // 使用参考骨长解两段关节，脚踝落在踏板上方，手腕对准车把，肘膝按各自方向弯曲。
        struct FLimb
        {
            int32 First, Middle, End;
            FVector Target, Pole;
            FQuat MiddleTurn = FQuat::Identity;
            FQuat EndTurn = FQuat::Identity;

            void Solve(FTransform& Root, const TArray<FTransform>& Ref)
            {
                const FTransform Joint = Ref[Middle] * Root;
                const FTransform Tip = Ref[End] * Joint;
                const FVector Upper = Joint.GetLocation() - Root.GetLocation();
                const FVector Lower = Tip.GetLocation() - Joint.GetLocation();
                const FVector Offset = Target - Root.GetLocation();
                const double A = Upper.Size(), B = Lower.Size();
                const double D = FMath::Clamp(Offset.Size(),FMath::Abs(A-B)+.1,A+B-.1);
                const double Along = (A*A-B*B+D*D)/(2.*D);
                const FVector Direction = Offset.GetSafeNormal();
                const FVector Bend = FVector::VectorPlaneProject(Pole,Direction).GetSafeNormal();
                const FVector Mid = Direction*Along + Bend*FMath::Sqrt(FMath::Max(0.,A*A-Along*Along));
                const FQuat Swing = FQuat::FindBetweenVectors(Upper,Mid);
                Root.SetRotation((Swing*Root.GetRotation()).GetNormalized());
                const FQuat Fold = FQuat::FindBetweenVectors(Swing.RotateVector(Lower),Direction*D-Mid);
                MiddleTurn = (Fold*Swing*Joint.GetRotation()).GetNormalized();
                if (EndTurn == FQuat::Identity) EndTurn = Tip.GetRotation();
            }
        };

        void CurlFingers(const FReferenceSkeleton& Bones, TArray<FTransform>& Pose)
        {
            static const FName Tips[] = {
                TEXT("index_03_l"), TEXT("middle_03_l"), TEXT("ring_03_l"), TEXT("pinky_03_l"),
                TEXT("index_03_r"), TEXT("middle_03_r"), TEXT("ring_03_r"), TEXT("pinky_03_r")
            };
            const auto& Ref = Bones.GetRefBonePose();
            for (FName Tip : Tips)
            {
                const int32 C = Bones.FindBoneIndex(Tip);
                if (C == INDEX_NONE) continue;
                const int32 B = Bones.GetParentIndex(C), A = Bones.GetParentIndex(B);
                for (int32 I : {A,B,C})
                {
                    Pose[I] = Ref[I] * Pose[Bones.GetParentIndex(I)];
                    const FQuat Bend(FVector::ForwardVector, I == B ? -.78 : -.48);
                    Pose[I].SetRotation(Bend * Pose[I].GetRotation());
                }
            }
        }
    }

    bool ApplyPose(USkeletalMeshComponent& Body, TArray<FTransform>& Pose)
    {
        auto* Player = Cast<AGHPlanetCharacter>(Body.GetOwner());
        if (!Player || !Player->Mount().IsMounted() || !Body.GetSkeletalMeshAsset()) return false;

        const double Speed = Player->GetVelocity().Dot(Player->GetActorForwardVector());
        if (auto* Wheel = Player->FindComponentByTag<UDynamicMeshComponent>(TEXT("MountWheel")))
        {
            // 轮缘沿地面滚动，使用角色的实际前向速度，静止时不会原地空转。
            const double Angle = Speed * Player->GetWorld()->GetDeltaSeconds() / 29.;
            Wheel->AddLocalRotation(FQuat(FVector::RightVector,Angle));
        }

        const auto& Bones = Body.GetSkeletalMeshAsset()->GetRefSkeleton();
        if (Pose.Num() != Bones.GetNum() || Pose.IsEmpty()) return false;
        const int32 Pelvis = Body.GetBoneIndex(TEXT("pelvis"));
        const int32 Spine = Body.GetBoneIndex(TEXT("spine_01"));
        const int32 Neck = Body.GetBoneIndex(TEXT("neck_01"));
        if (Pelvis < 0 || Spine < 0 || Neck < 0) return false;

        // Quinn 网格沿 +Y 朝前，+X 为左。车把中心高 108 厘米，踏板上沿高 20 厘米。
        FLimb Limbs[] = {
            { Body.GetBoneIndex(TEXT("thigh_l")), Body.GetBoneIndex(TEXT("calf_l")), Body.GetBoneIndex(TEXT("foot_l")),
                {20,2,29}, {.24,1,0} },
            { Body.GetBoneIndex(TEXT("thigh_r")), Body.GetBoneIndex(TEXT("calf_r")), Body.GetBoneIndex(TEXT("foot_r")),
                {-20,2,29}, {-.24,1,0} },
            { Body.GetBoneIndex(TEXT("upperarm_l")), Body.GetBoneIndex(TEXT("lowerarm_l")), Body.GetBoneIndex(TEXT("hand_l")),
                {17,18,111}, {.55,-.8,-.6} },
            { Body.GetBoneIndex(TEXT("upperarm_r")), Body.GetBoneIndex(TEXT("lowerarm_r")), Body.GetBoneIndex(TEXT("hand_r")),
                {-17,18,111}, {-.55,-.8,-.6} }
        };
        for (const auto& Limb : Limbs)
            if (Limb.First < 0 || Limb.Middle < 0 || Limb.End < 0 ||
                Bones.GetParentIndex(Limb.Middle) != Limb.First || Bones.GetParentIndex(Limb.End) != Limb.Middle)
                return false;
        Limbs[2].EndTurn = FRotationMatrix::MakeFromXY(FVector::RightVector,FVector::UpVector).ToQuat();
        Limbs[3].EndTurn = FRotationMatrix::MakeFromXY(-FVector::RightVector,-FVector::UpVector).ToQuat();

        // 消除跑步动画的交替迈步和根部起伏。下马后恢复动画蓝图本帧求得的姿态。
        const double Lean = .15 + .15*FMath::Clamp(Speed/Player->Mount().SpeedLimit(),0.,1.);
        const auto& Ref = Bones.GetRefBonePose();
        Pose[0] = Ref[0];
        for (int32 I = 1; I < Pose.Num(); ++I)
        {
            auto& Bone = Pose[I];
            Bone = Ref[I] * Pose[Bones.GetParentIndex(I)];
            if (I == Pelvis) Bone.SetLocation(FVector(0,-6,85));
            else if (I == Spine || I == Neck)
                Bone.SetRotation(FQuat(FVector::ForwardVector,I == Spine ? -Lean : Lean*.78) * Bone.GetRotation());
            for (auto& Limb : Limbs)
            {
                if (I == Limb.First) Limb.Solve(Bone,Ref);
                else if (I == Limb.Middle) Bone.SetRotation(Limb.MiddleTurn);
                else if (I == Limb.End) Bone.SetRotation(Limb.EndTurn);
            }
        }
        CurlFingers(Bones,Pose);
        return true;
    }
}
