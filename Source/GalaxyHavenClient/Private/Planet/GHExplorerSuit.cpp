#include "Planet/GHExplorerSuit.h"
#include "Planet/GHWorkPose.h"
#include "Debug/GHDebug.h"
#include "Mount/GHMountView.h"
#include "Planet/GHPlanetCharacter.h"
#include "Planet/GHCharacterMesh.h"
#include "Animation/AnimInstance.h"
#include "Components/CapsuleComponent.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/DynamicMeshComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Generators/SphereGenerator.h"
#include "Materials/MaterialInstanceDynamic.h"

namespace GH::Planet
{
    // Quinn 在网格空间沿 +Y 面向前方。保留动画蓝图给出的步态和手臂摆动，
    // 在当前关节上叠加弯膝、收身与翻转，组件、胶囊及相机不跟随翻转。
    static void AdjustTravelPose(USkeletalMeshComponent& Mesh, TArray<FTransform>& Pose)
    {
        const auto* Pawn = Cast<AGHPlanetCharacter>(Mesh.GetOwner());
        if (!Pawn || !Mesh.GetSkeletalMeshAsset()) return;
        float Phase;
        const auto Action = Pawn->GetTraversal(&Phase);
        if (!Pawn->bIsCrouched && Action == EGHTraversal::None) return;
        const auto& Bones = Mesh.GetSkeletalMeshAsset()->GetRefSkeleton();
        if (Pose.Num() != Bones.GetNum()) return;
        const bool bRoll = Action == EGHTraversal::Roll;
        const bool bSlide = Action == EGHTraversal::Slide;
        const double Blend = FMath::SmoothStep(0.,GH::Debug::Read(Pawn->GetWorld(), EGHParam::TravelBlend),
            double(FMath::Min(Phase,1.f-Phase)));
        const double Fold = bRoll ? Blend : 1.;
        const double Slide = bSlide ? Blend : 0.;
        const double Thigh = bRoll ? 102.*Fold : 57. + 30.*Slide;
        const double Shin = bRoll ? -148.*Fold : -114. + 89.*Slide;
        const double Spine = bRoll ? -58.*Fold : -26. + 64.*Slide;
        const FQuat Turn(FVector::ForwardVector,-2.*UE_PI*FMath::SmoothStep(0.,1.,double(Phase)));
        const FVector Pivot(0,0,53);
        const TArray<FTransform,TInlineAllocator<192>> Base(Pose);
        for (int32 I = 1; I < Pose.Num(); ++I)
        {
            const int32 Parent = Bones.GetParentIndex(I);
            auto& Bone = Pose[I];
            Bone = Base[I].GetRelativeTransform(Base[Parent]) * Pose[Parent];
            const FName Name = Bones.GetBoneName(I);
            double Bend = 0;
            if (Name == TEXT("pelvis")) Bone.AddToTranslation(FVector(0,-7.*Fold,-40.*Fold - 22.*Slide));
            else if (Name == TEXT("thigh_l") || Name == TEXT("thigh_r")) Bend = Thigh;
            else if (Name == TEXT("calf_l") || Name == TEXT("calf_r")) Bend = Shin;
            else if (Name == TEXT("foot_l") || Name == TEXT("foot_r")) Bend = -Thigh-Shin;
            else if (Name == TEXT("spine_01")) Bend = Spine;
            else if (Name == TEXT("neck_01")) Bend = bRoll ? -34.*Fold : -Spine*.8;
            else if (Name == TEXT("upperarm_l") || Name == TEXT("upperarm_r")) Bend = bRoll ? 82.*Fold : -Spine;
            if (Bend != 0)
                Bone.SetRotation((FQuat(FVector::ForwardVector,FMath::DegreesToRadians(Bend))*Bone.GetRotation()).GetNormalized());
        }
        if (bRoll)
        {
            for (auto& Bone : Pose)
            {
                Bone.SetLocation(Pivot + Turn.RotateVector(Bone.GetLocation()-Pivot));
                Bone.SetRotation(Turn * Bone.GetRotation());
            }
        }
    }

    // 只叠加上身动作。使用当前骨架和步态，预输入、网络校正和模拟代理共用相同姿态。
    static void AdjustStrike(const AGHPlanetCharacter& Pawn, USkeletalMeshComponent& Mesh, TArray<FTransform>& Pose)
    {
        float Phase;
        const auto Motion = Pawn.Actions().Current(&Phase);
        const int64 Held = Pawn.Actions().HeldMs();
        const bool bRaise = Motion == EGHMotion::Idle && Held >= 0;
        if ((!bRaise && Motion == EGHMotion::Idle) || !Mesh.GetSkeletalMeshAsset()) return;
        const auto& Bones = Mesh.GetSkeletalMeshAsset()->GetRefSkeleton();
        if (Pose.Num() != Bones.GetNum()) return;
        const bool bDash = Motion == EGHMotion::Dash;
        const bool bWind = bRaise || Motion == EGHMotion::Charge;
        const bool bHeavy = Motion == EGHMotion::Heavy;
        const uint8 Combo = Pawn.Actions().Combo();
        const double Side = Combo == 2 ? -1. : 1.;
        const double Reach = bWind ? 0. : GH::Debug::Read(Pawn.GetWorld(), EGHParam::StrikeReach) *
            (1. - FMath::SmoothStep(.32,1.,double(Phase))) *
            FMath::SmoothStep(0.,.22,double(Phase));
        const double Coil = bWind ? .15 + .85 * FMath::SmoothStep(0.,double(Pawn.Actions().ChargeTiming().HeavyMs),double(Held)) :
            bHeavy ? 1. - FMath::SmoothStep(0.,.20,double(Phase)) : 0.;
        const double Twist = Side * (Coil * 35. - Reach * (bDash ? 0. : Combo == 3 ? 39. : 24.));
        const TArray<FTransform,TInlineAllocator<192>> Base(Pose);
        for (int32 I = 1; I < Pose.Num(); ++I)
        {
            const int32 Parent = Bones.GetParentIndex(I);
            auto& Bone = Pose[I];
            Bone = Base[I].GetRelativeTransform(Base[Parent]) * Pose[Parent];
            const FName Name = Bones.GetBoneName(I);
            double Pitch = 0., Yaw = 0.;
            if (Name == TEXT("spine_01"))
            {
                Pitch = Coil * 9. - Reach * (bDash ? 28. : bHeavy ? 24. : 10.);
                Yaw = Twist;
            }
            else if (Name == TEXT("neck_01")) Yaw = -Twist*.8;
            else if (Name == TEXT("upperarm_r") || Name == TEXT("upperarm_l"))
            {
                const bool bRight = Name == TEXT("upperarm_r");
                const bool bPunch = bRight == (Side > 0.) || bHeavy || bWind;
                Pitch = bDash ? -Reach * 30. : bPunch ? Reach * 81. + Coil * 47. : Reach * 23.;
                Yaw = (bRight ? 1. : -1.) * (Coil * 28. - Reach * 13.);
            }
            else if (Name == TEXT("lowerarm_r") || Name == TEXT("lowerarm_l"))
            {
                const bool bPunch = (Name == TEXT("lowerarm_r")) == (Side > 0.);
                Pitch = Coil * 81. + Reach * (bPunch || bHeavy ? 6. : 52.);
            }
            if (Pitch != 0. || Yaw != 0.)
            {
                const FQuat Turn = FQuat(FVector::UpVector,FMath::DegreesToRadians(Yaw)) *
                    FQuat(FVector::ForwardVector,FMath::DegreesToRadians(Pitch));
                Bone.SetRotation((Turn*Bone.GetRotation()).GetNormalized());
            }
        }
    }

    bool FExplorerSuit::Dress(ACharacter& Character)
    {
        if (Character.GetMesh()->GetSkeletalMeshAsset()) return true;
        auto* Quinn = LoadObject<USkeletalMesh>(nullptr,
            TEXT("/Game/Characters/Mannequins/Meshes/SKM_Quinn_Simple.SKM_Quinn_Simple"));
        auto* Anim = LoadClass<UAnimInstance>(nullptr,
            TEXT("/Game/Characters/Mannequins/Anims/Unarmed/ABP_Unarmed.ABP_Unarmed_C"));
        if (!Quinn || !Anim) return false;
        auto* Mesh = Character.GetMesh();
        Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Mesh->SetRelativeLocationAndRotation(FVector(0,0,-Character.GetCapsuleComponent()->GetScaledCapsuleHalfHeight()),
            FRotator(0,-90,0));
        Mesh->SetSkeletalMeshAsset(Quinn);
        Mesh->SetAnimInstanceClass(Anim);
        CastChecked<UGHCharacterMesh>(Mesh)->AdjustPose.BindLambda([Work = MakeShared<FWorkPose>()]
            (USkeletalMeshComponent& Body, TArray<FTransform>& Pose)
        {
            if (GH::Mount::ApplyPose(Body, Pose)) return;
            const auto* Pawn = Cast<AGHPlanetCharacter>(Body.GetOwner());
            const bool bRoll = Pawn && Pawn->GetTraversal() == EGHTraversal::Roll;
            if (!bRoll) AdjustTravelPose(Body, Pose);
            const bool bAuthored = Work->Apply(Body, Pose);
            if (bRoll && !bAuthored) AdjustTravelPose(Body, Pose);
            FExplorerSuit::AnimateEquipment(Body, Pose, bAuthored);
            if (Pawn && Pawn->GetTraversal() == EGHTraversal::None) AdjustStrike(*Pawn,Body,Pose);
        });
        if (auto* Player = Cast<AGHPlanetCharacter>(&Character))
        {
            Player->Hands().Changed.BindStatic(&FExplorerSuit::ShowEquipment);
            ShowEquipment(*Player);
        }
        // 网络平滑会使用角色缓存的网格偏移，避免远端模型悬空或朝向错误。
        Character.CacheInitialMeshOffset(Mesh->GetRelativeLocation(), Mesh->GetRelativeRotation());
        return true;
    }

    bool FExplorerSuit::Attach(ACharacter& Character)
    {
        if (!Dress(Character)) return false;
        Shadow = Character.FindComponentByTag<UDynamicMeshComponent>(TEXT("SuitShadow"));
        if (Shadow.IsValid()) return true;

        // Entry 场景没有灯光。为默认金属材质补光，灯具随角色的局部竖直方向旋转。
        const auto Light = [&Character](FRotator Direction, float Strength, FColor Color)
        {
            auto* Lamp = NewObject<UDirectionalLightComponent>(&Character);
            Lamp->SetupAttachment(Character.GetRootComponent());
            Lamp->SetMobility(EComponentMobility::Movable);
            Lamp->SetRelativeRotation(Direction);
            Lamp->SetCastShadows(false);
            Lamp->SetIntensity(Strength);
            Lamp->SetForwardShadingPriority(FMath::RoundToInt(Strength));
            Lamp->SetLightColor(Color);
            Lamp->RegisterComponent();
        };
        Light(FRotator(-38,32,0), 7.f, FColor(255,244,225));
        Light(FRotator(-18,157,0), 5.f, FColor(202,227,255));
        Light(FRotator(12,-74,0), 3.f, FColor(145,205,255));

        // 无光照地表不能接收投影，保留沿当地重力投射的接触阴影。
        auto* Base = LoadObject<UMaterialInterface>(nullptr,
            TEXT("/Engine/EngineDebugMaterials/M_SimpleUnlitTranslucent.M_SimpleUnlitTranslucent"));
        if (Base)
        {
            auto* Tint = UMaterialInstanceDynamic::Create(Base, &Character);
            Tint->SetVectorParameterValue(TEXT("Color"), FLinearColor(0,0,.004f,.32f));
            UE::Geometry::FSphereGenerator Sphere;
            Sphere.NumPhi = 6;
            Sphere.NumTheta = 24;
            Sphere.Radius = 1;
            Sphere.Generate();
            Shadow = NewObject<UDynamicMeshComponent>(&Character);
            Shadow->ComponentTags.Add(TEXT("SuitShadow"));
            Shadow->SetCollisionEnabled(ECollisionEnabled::NoCollision);
            Shadow->SetTangentsType(EDynamicMeshComponentTangentsMode::NoTangents);
            Shadow->SetWorldScale3D(FVector(32,26,1));
            Shadow->SetMesh(UE::Geometry::FDynamicMesh3(&Sphere));
            Shadow->SetMaterial(0, Tint);
            Shadow->SetVisibility(false);
            Shadow->RegisterComponent();
        }
        return true;
    }

    void FExplorerSuit::UpdateShadow(const ACharacter& Character) const
    {
        if (!Shadow.IsValid()) return;
        const FVector Origin = Character.GetActorLocation();
        FHitResult Hit;
        const bool bHit = Character.GetWorld()->LineTraceSingleByChannel(Hit, Origin,
            Origin + Character.GetCharacterMovement()->GetGravityDirection() * 280, ECC_Visibility,
            FCollisionQueryParams(SCENE_QUERY_STAT(SuitShadow), true, &Character));
        Shadow->SetVisibility(bHit);
        if (bHit)
        {
            const auto Rotation = FRotationMatrix::MakeFromZX(Hit.ImpactNormal, Character.GetActorForwardVector());
            Shadow->SetWorldLocationAndRotation(Hit.ImpactPoint + Hit.ImpactNormal, Rotation.ToQuat());
        }
    }
}
