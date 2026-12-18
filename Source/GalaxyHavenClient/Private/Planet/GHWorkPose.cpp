#include "Planet/GHWorkPose.h"
#include "Planet/GHPlanetCharacter.h"
#include "Animation/AnimInstance.h"
#include "Animation/AnimSequence.h"
#include "Animation/AttributesRuntime.h"
#include "AnimationRuntime.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Misc/PackageName.h"

namespace GH::Planet
{
    namespace
    {
        UAnimSequence* LoadClip(const TCHAR* Name)
        {
            const FString Package = FString::Printf(TEXT("/Game/Characters/Mannequins/Anims/Construction/GH_%s"),Name);
            if (!FPackageName::DoesPackageExist(Package)) return nullptr;
            return LoadObject<UAnimSequence>(nullptr,*(Package + TEXT(".GH_") + Name));
        }

        float Envelope(float Phase, float In, float Out)
        {
            return FMath::SmoothStep(0.f,In,Phase) * FMath::SmoothStep(0.f,Out,1.f-Phase);
        }

        // 只取当前 LOD 需要的骨骼。局部空间混合避免手肘缩短，根、胶囊和相机不参与。
        bool BlendClip(USkeletalMeshComponent& Mesh, TArray<FTransform>& Pose, UAnimSequence* Clip,
            float Phase, float Weight, float Legs, const FQuat& Aim = FQuat::Identity)
        {
            if (!Clip || !Mesh.GetAnimInstance() || !Mesh.GetSkeletalMeshAsset() ||
                Clip->GetSkeleton() != Mesh.GetSkeletalMeshAsset()->GetSkeleton()) return false;
            const auto& Bones = Mesh.GetSkeletalMeshAsset()->GetRefSkeleton();
            const auto& Required = Mesh.GetAnimInstance()->GetRequiredBones();
            if (Pose.Num() != Bones.GetNum() || !Required.IsValid()) return false;
            if (Weight <= 0.f) return true;
            FMemMark Mark(FMemStack::Get());
            FCompactPose Local;
            Local.SetBoneContainer(&Required);
            Local.ResetToRefPose();
            FBlendedCurve Curve;
            Curve.InitFrom(Required);
            UE::Anim::FStackAttributeContainer Attributes;
            FAnimationPoseData Data(Local,Curve,Attributes);
            Clip->GetBonePose(Data,FAnimExtractContext(double(Phase)*Clip->GetPlayLength()));
            const int32 Spine = Mesh.GetBoneIndex(TEXT("spine_01"));
            const TArray<FTransform,TInlineAllocator<192>> Base(Pose);
            for (const auto Index : Local.ForEachBoneIndex())
            {
                const int32 I = Required.MakeMeshPoseIndex(Index).GetInt();
                if (I <= 0) continue;
                const float Alpha = I == Spine || Bones.BoneIsChildOf(I,Spine) ? Weight : Weight*Legs;
                if (Alpha <= 0.f) continue;
                const int32 Parent = Bones.GetParentIndex(I);
                FTransform Mixed;
                Mixed.Blend(Base[I].GetRelativeTransform(Base[Parent]),Local[Index],Alpha);
                Pose[I] = Mixed * Pose[Parent];
                if (I == Spine) Pose[I].SetRotation(Aim * Pose[I].GetRotation());
            }
            return true;
        }
    }

    FWorkPose::FWorkPose()
        : Mine(LoadClip(TEXT("Mine"))), Pickup(LoadClip(TEXT("Pickup"))), Carry(LoadClip(TEXT("Carry"))),
          Place(LoadClip(TEXT("Place"))), Roll(LoadClip(TEXT("Roll")))
    {
    }

    bool FWorkPose::Apply(USkeletalMeshComponent& Mesh, TArray<FTransform>& Pose)
    {
        auto* Pawn = Cast<AGHPlanetCharacter>(Mesh.GetOwner());
        if (!Pawn) return false;
        float Phase;
        const auto Travel = Pawn->GetTraversal(&Phase);
        if (Travel == EGHTraversal::Roll)
            return BlendClip(Mesh,Pose,Roll.Get(),Phase,Envelope(Phase,.14f,.20f),1.f);
        if (Travel != EGHTraversal::None) return false;

        auto& Hands = Pawn->Hands();
        FVector Target;
        if (Hands.GetUse(Phase,Target))
        {
            if (Pawn->HeldItem() != EGHHeldItem::Pickaxe || !Mine.IsValid()) return false;
            const float Weight = Envelope(Phase,.12f,.18f);
            const FVector Aim = Mesh.GetComponentTransform().InverseTransformPosition(Target) - FVector(0,0,130);
            const double Yaw = FMath::Clamp(FMath::Atan2(-Aim.X,Aim.Y),-1.12,1.12);
            const double Pitch = FMath::Clamp(FMath::Atan2(Aim.Z,Aim.Size2D())+.35,-.45,.65);
            const FQuat Turn = FQuat(FVector::UpVector,Yaw*Weight) *
                FQuat(FVector::ForwardVector,Pitch*Weight*FMath::SmoothStep(.55f,.80f,Phase));
            // 镐落下后留出收手时间，连点节拍仍取自装备组件。
            return BlendClip(Mesh,Pose,Mine.Get(),FMath::Min(1.f,Phase*1.13f),Weight,0.f,Turn);
        }

        auto* World = Pawn->GetWorld();
        CarryWeight = FMath::FInterpConstantTo(CarryWeight,Hands.IsCarrying() ? 1.f : 0.f,World->GetDeltaSeconds(),6.f);
        if (CarryWeight > 0 && Carry.IsValid())
            BlendClip(Mesh,Pose,Carry.Get(),FMath::Frac(World->GetTimeSeconds()/Carry->GetPlayLength()),CarryWeight,0.f);

        float Age;
        const auto Gesture = Hands.GetGesture(Age);
        if (Gesture == EGHWorkGesture::None) return false;
        const bool bPickup = Gesture == EGHWorkGesture::Pickup;
        Phase = Age / (bPickup ? .92f : .65f);
        if (Phase >= 1.f) return false;
        const float Legs = Pawn->bIsCrouched || !Pawn->GetCharacterMovement()->IsMovingOnGround() ? 0.f :
            1.f-FMath::SmoothStep(5.f,85.f,float(Pawn->GetVelocity().Size()));
        BlendClip(Mesh,Pose,bPickup ? Pickup.Get() : Place.Get(),Phase,
            Envelope(Phase,.12f,bPickup ? .30f : .23f),Legs);
        return false;
    }
}
