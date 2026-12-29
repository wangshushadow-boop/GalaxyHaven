#include "Animation/GHAirJumpPose.h"
#include "Animation/GHLimb.h"
#include "Animation/GHPoseTypes.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Materials/MaterialInstanceDynamic.h"

namespace GH::Animation
{
    void FAirJumpPose::Prepare(AActor& Owner)
    {
        auto* Plane = LoadObject<UStaticMesh>(nullptr,TEXT("/Engine/BasicShapes/Plane.Plane"));
        auto* Material = LoadObject<UMaterialInterface>(nullptr,TEXT("/Game/Characters/A6/M_AirStep.M_AirStep"));
        if (!Plane || !Material) return;
        auto* Step = NewObject<UStaticMeshComponent>(&Owner);
        Step->ComponentTags.Add(TEXT("AirStep"));
        Step->SetStaticMesh(Plane);
        Step->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Step->SetCanEverAffectNavigation(false);
        Step->SetCastShadow(false);
        Step->SetVisibility(false);
        Step->SetWorldScale3D(FVector(2.2));
        Step->CreateDynamicMaterialInstance(0,Material);
        Step->RegisterComponent();
        Ring = Step;
    }

    void FAirJumpPose::Apply(USkeletalMeshComponent& Body, TArray<FTransform>& Pose, float Age, bool bSwing, FPoseTrace& Trace)
    {
        constexpr float FlashDuration = .44f, Duration = .58f;
        auto* Step = Ring.Get();
        if (Step && Age > 0.f && Age < FlashDuration)
        {
            // 只在起跳时定位一次，光环留在当地切平面上，随动作进度扩散。
            if (!Step->IsVisible())
            {
                const FVector Origin = Body.GetComponentLocation() - Body.GetOwner()->GetVelocity()*Age;
                Step->SetWorldLocationAndRotation(Origin,Body.GetComponentQuat());
                Step->SetVisibility(true);
            }
            Step->SetScalarParameterValueOnMaterials(TEXT("Phase"),Age / FlashDuration);
        }
        else if (Step && Step->IsVisible()) Step->SetVisibility(false);
        if (Age <= 0.f || Age >= Duration) return;
        const auto& Bones = Body.GetSkeletalMeshAsset()->GetRefSkeleton();
        const int32 Hip = Body.GetBoneIndex(TEXT("pelvis"));
        const int32 Spine = Body.GetBoneIndex(TEXT("spine_01"));
        const int32 Neck = Body.GetBoneIndex(TEXT("neck_01"));
        if (Pose.Num() != Bones.GetNum() || Hip < 1 || Spine < 1 || Neck < 1) return;

        // 双臂前摆带动收腹，两膝同时靠向胸前。出翻时展开四肢，融回原有下落姿态。
        const float Weight = FMath::SmoothStep(0.f,.075f,Age) * (1.f-FMath::SmoothStep(.45f,Duration,Age));
        const double Tuck = FMath::SmoothStep(.06f,.2f,Age);
        const double Open = FMath::SmoothStep(.32f,.49f,Age);
        const double Curl = Tuck * (1.-Open);
        const auto Center = Pose[Hip].GetLocation();
        const auto Sweep = [&](FVector From, FVector Fold, FVector Extend)
        {
            return Center + FMath::Lerp(FMath::Lerp(From,Fold,Tuck),Extend,Open);
        };
        FLimb Limbs[] = {
            {Body.GetBoneIndex(TEXT("thigh_r")),Body.GetBoneIndex(TEXT("calf_r")),Body.GetBoneIndex(TEXT("foot_r")),
                Sweep({-15,-19,-64},{-15,14,-20},{-17,-18,-74}),{-.18,1,0}},
            {Body.GetBoneIndex(TEXT("thigh_l")),Body.GetBoneIndex(TEXT("calf_l")),Body.GetBoneIndex(TEXT("foot_l")),
                Sweep({15,-12,-61},{16,19,-17},{18,21,-63}),{.22,1,0}},
            {Body.GetBoneIndex(TEXT("upperarm_r")),Body.GetBoneIndex(TEXT("lowerarm_r")),Body.GetBoneIndex(TEXT("hand_r")),
                Sweep({-44,46,54},{-27,36,3},{-64,17,26}),{-.65,-.3,-1}},
            {Body.GetBoneIndex(TEXT("upperarm_l")),Body.GetBoneIndex(TEXT("lowerarm_l")),Body.GetBoneIndex(TEXT("hand_l")),
                Sweep({44,46,54},{27,38,6},{64,-8,23}),{.65,-.3,-1}}
        };
        const auto& Ref = Bones.GetRefBonePose();
        const int32 Count = bSwing ? 4 : 2;
        for (int32 K = 0; K < Count; ++K)
        {
            auto& Limb = Limbs[K];
            if (Limb.First < 1 || Limb.Middle < 1 || Limb.End < 1 ||
                Bones.GetParentIndex(Limb.Middle) != Limb.First || Bones.GetParentIndex(Limb.End) != Limb.Middle)
                return;
            if (K < 2)
            {
                const auto Foot = Ref[Limb.End] * Ref[Limb.Middle] * Ref[Limb.First] * Ref[Hip];
                const double Point = FMath::Lerp(-.42,-.77,Curl);
                Limb.EndTurn = FQuat(FVector::ForwardVector,Point) * Foot.GetRotation();
            }
        }

        // 按局部旋转混合，保留骨长、根位移和手持动作。只在空手时让躯干和双臂一起摆动。
        for (int32 I = Pose.Num()-1; I > 0; --I)
            Pose[I] = Pose[I].GetRelativeTransform(Pose[Bones.GetParentIndex(I)]);
        TArray<FTransform,TInlineAllocator<192>> Target;
        Target.SetNum(Pose.Num());
        Target[0] = Pose[0];
        for (int32 I = 1; I < Pose.Num(); ++I)
        {
            const int32 Parent = Bones.GetParentIndex(I);
            auto& Bone = Target[I];
            Bone = Pose[I] * Target[Parent];
            if (bSwing && (I == Spine || I == Neck))
            {
                const double Lean = (I == Spine ? -.76 : -.44)*Curl;
                Bone.SetRotation(FQuat(FVector::ForwardVector,Lean) * Bone.GetRotation());
            }
            for (int32 K = 0; K < Count; ++K)
            {
                auto& Limb = Limbs[K];
                if (I == Limb.First)
                {
                    Bone = Ref[I] * Target[Parent];
                    Limb.Solve(Bone,Ref);
                }
                else if (I == Limb.Middle) Bone.SetRotation(Limb.MiddleTurn);
                else if (I == Limb.End && K < 2) Bone.SetRotation(Limb.EndTurn);
            }
            Pose[I].BlendWith(Bone.GetRelativeTransform(Target[Parent]),Weight);
            Pose[I] *= Pose[Parent];
        }
        // Quinn 网格朝 +Y。围绕收拢后的身体中心向前翻一周，不转动胶囊、相机或根骨。
        if (Age > .045f && Age < .495f)
        {
            const FQuat Turn(FVector::ForwardVector,-2.*UE_PI*FMath::SmoothStep(.045,.495,double(Age)));
            const FVector Pivot = Center + FVector(0,19,10)*Curl;
            for (int32 I = 1; I < Pose.Num(); ++I)
            {
                auto& Bone = Pose[I];
                Bone.SetLocation(Center + Turn.RotateVector(Bone.GetLocation()-Pivot));
                Bone.SetRotation(Turn * Bone.GetRotation());
            }
        }
        if (Trace.Clip.IsNone())
        {
            Trace.Clip = TEXT("ProceduralAirJump");
            Trace.Phase = Age / Duration;
            Trace.Weight = Weight;
        }
    }
}
