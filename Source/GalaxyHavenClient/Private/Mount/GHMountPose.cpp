#include "Mount/GHMountView.h"
#include "Animation/GHLimb.h"
#include "Mount/GHMountComponent.h"
#include "Planet/GHPlanetCharacter.h"
#include "Components/DynamicMeshComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"

namespace GH::Mount
{
    namespace
    {
        using Animation::FLimb;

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
        if (!Player || (!Player->Mount().IsMounted() && !Player->IsPiloting()) || !Body.GetSkeletalMeshAsset()) return false;

        const double Speed = Player->GetVelocity().Dot(Player->GetActorForwardVector());
        if (auto* Wheel = Player->FindComponentByTag<UDynamicMeshComponent>(TEXT("MountWheel")); Wheel && Wheel->IsVisible())
        {
            // 轮缘沿地面滚动，使用角色的实际前向速度，静止时不会原地空转。
            const double Angle = Speed * Player->GetWorld()->GetDeltaSeconds() / 29.;
            Wheel->AddLocalRotation(FQuat(FVector::RightVector,Angle));
        }

        const auto& Bones = Body.GetSkeletalMeshAsset()->GetRefSkeleton();
        if (Pose.Num() != Bones.GetNum() || Pose.IsEmpty()) return false;
        // Quinn 网格沿 +Y 朝前，+X 为左。车把中心高 108 厘米，踏板上沿高 20 厘米。
        FLimb Limbs[] = {
            FLimb::Leg(Bones,true,{20,2,29}, {.24,1,0}),
            FLimb::Leg(Bones,false,{-20,2,29}, {-.24,1,0}),
            FLimb::Arm(Bones,true,{17,18,111}, {.55,-.8,-.6}),
            FLimb::Arm(Bones,false,{-17,18,111}, {-.55,-.8,-.6})
        };
        Limbs[2].EndTurn = FRotationMatrix::MakeFromXY(FVector::RightVector,FVector::UpVector).ToQuat();
        Limbs[3].EndTurn = FRotationMatrix::MakeFromXY(-FVector::RightVector,-FVector::UpVector).ToQuat();

        // 消除跑步动画的交替迈步和根部起伏。下马后恢复动画蓝图本帧求得的姿态。
        const double Lean = .15 + .15*FMath::Clamp(Speed/FMath::Max(1.f, Player->GetCharacterMovement()->GetMaxSpeed()),0.,1.);
        if (!Animation::ApplyFixedPose(Bones,Pose,Limbs,FVector(0,-6,85),-Lean,Lean*.78)) return false;
        CurlFingers(Bones,Pose);
        return true;
    }
}
