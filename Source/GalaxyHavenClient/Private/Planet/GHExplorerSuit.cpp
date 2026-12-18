#include "Planet/GHExplorerSuit.h"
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
