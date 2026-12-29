#include "Planet/GHExplorerSuit.h"
#include "Planet/GHGunRecoil.h"
#include "Planet/GHWorkPose.h"
#include "Animation/GHPoseProfile.h"
#include "Animation/GHAirJumpPose.h"
#include "Animation/GHAnimLibrary.h"
#include "Animation/GHCombatPose.h"
#include "Animation/GHLimb.h"
#include "Mount/GHMountComponent.h"
#include "Planet/GHToolPose.h"
#include "Planet/GHSwordContact.h"
#include "Debug/GHDebug.h"
#include "Mount/GHMountView.h"
#include "Planet/GHPlanetCharacter.h"
#include "Planet/GHCharacterMesh.h"
#include "Animation/AnimInstance.h"
#include "Components/CapsuleComponent.h"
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
            for (int32 I = 1; I < Pose.Num(); ++I)
            {
                auto& Bone = Pose[I];
                Bone.SetLocation(Pivot + Turn.RotateVector(Bone.GetLocation()-Pivot));
                Bone.SetRotation(Turn * Bone.GetRotation());
            }
        }
    }

    namespace
    {
        bool ApplyClimbPose(USkeletalMeshComponent& Body, TArray<FTransform>& Pose, float Phase)
        {
            const auto& Bones = Body.GetSkeletalMeshAsset()->GetRefSkeleton();
            const int32 Pelvis = Body.GetBoneIndex(TEXT("pelvis"));
            const int32 Spine = Body.GetBoneIndex(TEXT("spine_01"));
            const int32 Neck = Body.GetBoneIndex(TEXT("neck_01"));
            if (Pose.Num() != Bones.GetNum() || Pelvis < 0 || Spine < 0 || Neck < 0) return false;

            // 每上升一米循环一次。左手与右脚同时支撑半程，再离墙抬高换点。
            const auto Target = [Phase](double Side, bool bHand)
            {
                const double T = (Side > 0.) == bHand ? Phase : FMath::Frac(Phase + .5);
                const double Lift = T < .5 ? 0. : FMath::Sin(2.*UE_PI*(T-.5));
                const double Height = T < .5 ? 25.-100.*T : -25.+50.*FMath::SmoothStep(.5,1.,T);
                return bHand ? FVector(24.*Side,31.-10.*Lift,154.+Height)
                             : FVector(19.*Side,14.-9.*Lift,36.+Height);
            };
            Animation::FLimb Limbs[] = {
                {Body.GetBoneIndex(TEXT("thigh_l")),Body.GetBoneIndex(TEXT("calf_l")),Body.GetBoneIndex(TEXT("foot_l")),
                    Target(1.,false),{1.,.65,0.}},
                {Body.GetBoneIndex(TEXT("thigh_r")),Body.GetBoneIndex(TEXT("calf_r")),Body.GetBoneIndex(TEXT("foot_r")),
                    Target(-1.,false),{-1.,.65,0.}},
                {Body.GetBoneIndex(TEXT("upperarm_l")),Body.GetBoneIndex(TEXT("lowerarm_l")),Body.GetBoneIndex(TEXT("hand_l")),
                    Target(1.,true),{.85,-.65,-1.}},
                {Body.GetBoneIndex(TEXT("upperarm_r")),Body.GetBoneIndex(TEXT("lowerarm_r")),Body.GetBoneIndex(TEXT("hand_r")),
                    Target(-1.,true),{-.85,-.65,-1.}}
            };
            for (const auto& Limb : Limbs)
                if (Limb.First < 0 || Limb.Middle < 0 || Limb.End < 0 ||
                    Bones.GetParentIndex(Limb.Middle) != Limb.First || Bones.GetParentIndex(Limb.End) != Limb.Middle)
                    return false;
            // 双掌贴墙，手指朝上。Quinn 左右手的局部指向相反。
            Limbs[2].EndTurn = FRotationMatrix::MakeFromXY(FVector::UpVector,-FVector::RightVector).ToQuat();
            Limbs[3].EndTurn = FRotationMatrix::MakeFromXY(-FVector::UpVector,FVector::RightVector).ToQuat();
            const auto& Ref = Bones.GetRefBonePose();
            for (int32 I = 1; I < Pose.Num(); ++I)
            {
                auto& Bone = Pose[I];
                Bone = Ref[I] * Pose[Bones.GetParentIndex(I)];
                if (I == Pelvis) Bone.SetLocation(FVector(-3.*FMath::Sin(2.*UE_PI*Phase),-10.,88.));
                else if (I == Spine || I == Neck)
                    Bone.SetRotation(FQuat(FVector::ForwardVector,I == Spine ? -.21 : .42) * Bone.GetRotation());
                for (auto& Limb : Limbs)
                {
                    if (I == Limb.First) Limb.Solve(Bone,Ref);
                    else if (I == Limb.Middle) Bone.SetRotation(Limb.MiddleTurn);
                    else if (I == Limb.End) Bone.SetRotation(Limb.EndTurn);
                }
            }
            return true;
        }

        struct FCharacterPose
        {
            GH::Animation::FAnimLibrary Library;
            GH::Animation::FCombatPose Combat;
            GH::Animation::FAirJumpPose AirJump;
            FWorkPose Work;
            FToolPose Tool;
            FSwordContact SwordContact;

            float Raise = 0.f;
            int32 StowedEntry = INDEX_NONE;
            double Stride = 0., GaitWeight = 0.;

            void ApplyForwardGait(USkeletalMeshComponent& Body, TArray<FTransform>& Pose,
                const AGHPlanetCharacter& Pawn, const Animation::FPoseInput& Input)
            {
                const auto* Movement = Pawn.GetCharacterMovement();
                bool bGround = Movement->IsMovingOnGround();
                if (Pawn.GetLocalRole() == ROLE_SimulatedProxy)
                {
                    // 远端在球面上外推时会短暂离地，以专服同步的移动模式决定是否结束步态。
                    TEnumAsByte<EMovementMode> Mode, GroundMode;
                    uint8 CustomMode;
                    Movement->UnpackNetworkMovementMode(Pawn.GetReplicatedMovementMode(),Mode,CustomMode,GroundMode);
                    bGround = Mode == MOVE_Walking || Mode == MOVE_NavWalking;
                }
                if (Input.Base != Animation::EBase::Travel || Pawn.bIsCrouched || !bGround)
                {
                    Stride = GaitWeight = 0.;
                    return;
                }
                // Quinn 网格沿 +Y 前进。用角色切平面上的速度，避免走向世界 Z 时混入待机。
                const FVector Local = Body.GetComponentQuat().UnrotateVector(Pawn.GetVelocity());
                const double Speed = Local.Size2D();
                const double Forward = Speed > 5. ? FMath::SmoothStep(.75,.98,Local.Y/Speed) : 0.;
                const double Target = Forward * FMath::SmoothStep(5.,230.,Speed);
                GaitWeight = FMath::FInterpConstantTo(GaitWeight,Target,double(Input.Delta),10.);
                if (GaitWeight <= 0.)
                {
                    Stride = 0.;
                    return;
                }
                // 原片分别含两轮走步和三轮跑步，每轮前进约 225 和 350 厘米。切换速度时保持同脚着地。
                const double Run = FMath::SmoothStep(300.,600.,Speed);
                Stride = FMath::Fmod(Stride + Speed*Input.Delta/FMath::Lerp(225.,350.,Run),6.);
                Library.BlendForwardGait(Body,Pose,Stride,Run,GaitWeight);
            }

            void ApplyGun(USkeletalMeshComponent& Body, TArray<FTransform>& Pose, const AGHPlanetCharacter& Pawn,
                const Animation::FPoseInput& Input, Animation::FPoseTrace& Trace)
            {
                using namespace GH::Animation;
                struct FClips { FName Ready, Aim, Fire, Reload; };
                static const FClips Rifle{TEXT("RifleReady"),TEXT("RifleAim"),TEXT("RifleFire"),TEXT("RifleReload")};
                static const FClips Pistol{TEXT("PistolReady"),TEXT("PistolAim"),TEXT("PistolFire"),TEXT("PistolReload")};
                static const FClips Long{TEXT("LongPistolReady"),TEXT("LongPistolAim"),TEXT("LongPistolFire"),TEXT("LongPistolReload")};
                const auto Entry = Pack::EEntry(Pawn.Hands().HeldEntry());
                const auto& Clips = Entry == Pack::EEntry::Rifle ? Rifle : Entry == Pack::EEntry::Pistol ? Pistol : Long;
                const bool Reload = Pawn.Ranged().Reloading();
                const bool Fire = Input.bUsing && !Reload;
                const FVector Sight = Pawn.Ranged().GunSight();
                Raise = FMath::FInterpTo(Raise, !Sight.IsNearlyZero() && !Reload ? 1.f : 0.f, Input.Delta, 16.f);
                const float Time = Body.GetWorld()->GetTimeSeconds();
                const auto Play = [&](FName Clip, float Weight, FQuat Turn, bool bLoop)
                {
                    const float Phase = bLoop ? Time / FMath::Max(.01f,Library.Length(Clip)) : Input.ToolPhase;
                    if (Library.Blend(Body,Pose,Clip,Phase,Weight,0.f,Turn,EClipMode::Weapon))
                    {
                        Trace.Clip = Clip;
                        Trace.Phase = Phase;
                        Trace.Weight = Weight;
                    }
                    else Trace.Reason = TEXT("GunClip");
                };
                // 绕腰部抬枪，肩膀和双臂一起后收，保留原片两手相对枪身的握点。
                const FVector Direction = Fire ? (Input.Target-Pawn.Ranged().ShotOrigin()).GetSafeNormal() : Sight;
                const FVector Local = Body.GetComponentTransform().InverseTransformVectorNoScale(Direction);
                const double Yaw = FMath::Clamp(FMath::Atan2(-Local.X,Local.Y),-1.2,1.2);
                const double Pitch = FMath::Clamp(FMath::Asin(Local.Z),-1.05,1.05);
                const double Kick = Fire ? FMath::DegreesToRadians(GunRecoil(Entry,Input.ToolPhase).PitchDeg) : 0.;
                const FQuat Aim = FQuat(FVector::UpVector,Yaw) * FQuat(FVector::ForwardVector,Pitch+Kick);
                Play(Clips.Ready,1.f,FQuat::Identity,true);
                if (Raise>.001f) Play(Clips.Aim,Raise,FQuat::Slerp(FQuat::Identity,Aim,Raise),true);
                if (Input.bUsing)
                {
                    const float Out = 1.f - FMath::SmoothStep(.78f,1.f,Input.ToolPhase);
                    const float Weight = Reload ? FMath::SmoothStep(0.f,.06f,Input.ToolPhase)*Out : Out;
                    Play(Reload ? Clips.Reload : Clips.Fire,Weight,Reload ? FQuat::Identity :
                        FQuat::Slerp(FQuat::Identity,Aim,Weight*(1.f - Raise*(1.f-Weight))),false);
                }
            }

            void Apply(USkeletalMeshComponent& Body, TArray<FTransform>& Pose)
            {
                using namespace GH::Animation;
#if WITH_DEV_AUTOMATION_TESTS
                FPoseProfile Profile;
#endif
                auto* Pawn = Cast<AGHPlanetCharacter>(Body.GetOwner());
                if (!Pawn || !Body.GetSkeletalMeshAsset() || !Body.GetWorld()) return;
                const auto& Hands = Pawn->Hands();
                FPoseInput Input;
                Input.Action = Pawn->Actions().View();
                Input.Counter = Pawn->Actions().LastCounter();
                Input.Delta = Body.GetWorld()->GetDeltaSeconds();
                Input.Health = Pawn->Health();
                const auto Travel = Pawn->GetTraversal(&Input.TravelPhase);
                if (Input.Health <= 0) Input.Base = EBase::Down;
                else if (Pawn->Mount().IsMounted()) Input.Base = EBase::Mounted;
                else if (Travel == EGHTraversal::Roll) Input.Base = EBase::Roll;
                else if (Travel == EGHTraversal::Slide) Input.Base = EBase::Slide;
                else if (Travel == EGHTraversal::Climb) Input.Base = EBase::Climb;
                Input.Item = Hands.HeldItem();
                Input.bUsing = GH::Planet::IsRanged(Input.Item)
                    ? Pawn->Ranged().GetUse(Input.ToolPhase, Input.Target)
                    : Hands.GetUse(Input.ToolPhase, Input.Target);
                Input.bCarrying = Hands.IsCarrying();
                Input.Gesture = Hands.GetGesture(Input.GestureAge);
                Input.GestureId = Hands.GestureId();
                Input.GestureDuration = Hands.GestureDuration();
                const bool Gesture = Input.Gesture != EGHWorkGesture::None && !Input.bUsing;
                if (Gesture) Input.Target = Hands.GestureTarget();
                if (Gesture || Input.Item == EGHHeldItem::Sword)
                {
                    Input.Speed = Gesture ? Pawn->GetVelocity().Size() :
                        FVector::VectorPlaneProject(Pawn->GetVelocity(),Body.GetUpVector()).Size();
                    Input.bLegs = !Pawn->bIsCrouched && Pawn->GetCharacterMovement()->IsMovingOnGround();
                }

                const auto Plan = Resolve(Input);
                FPoseTrace Trace;
                Trace.Plan = Plan;
                ApplyForwardGait(Body,Pose,*Pawn,Input);
                // 攀爬临时隐藏手持模型，保留装备系统独立控制的可见性和穿戴件。
                const int32 Stow = Plan.Base == EBase::Climb ? Hands.HeldEntry() : INDEX_NONE;
                if (StowedEntry != Stow)
                {
                    StowedEntry = Stow;
                    for (const FName Tag : {FName(TEXT("HandTool")),FName(TEXT("KnightSword")),
                        FName(TEXT("LongBow")),FName(TEXT("Firearm"))})
                        if (auto* Part = Pawn->FindComponentByTag<UMeshComponent>(Tag))
                            Part->SetHiddenInGame(Stow != INDEX_NONE,true);
                }
                if (Plan.Base == EBase::Climb)
                {
                    if (ApplyClimbPose(Body,Pose,Input.TravelPhase))
                    {
                        Trace.Clip = TEXT("ProceduralClimb");
                        Trace.Phase = Input.TravelPhase;
                        Trace.Weight = 1.f;
                    }
                    else Trace.Reason = TEXT("ClimbSkeleton");
                }
                else if (Plan.Base == EBase::Mounted)
                {
                    if (!GH::Mount::ApplyPose(Body,Pose)) Trace.Reason = TEXT("MountSkeleton");
                }
                else if ((Plan.Base == EBase::Travel && !Pawn->GetCharacterMovement()->IsFalling()) || Plan.Base == EBase::Slide)
                    AdjustTravelPose(Body,Pose);
                Work.Apply(Body,Pose,Input,Plan,Library,Trace);
                if (Plan.Base == EBase::Roll && Trace.Clip.IsNone()) AdjustTravelPose(Body,Pose);
                Tool.PrepareSword(Body,Pose,Input,Plan);
                Combat.Apply(Body,Pose,Input,Plan,Library,Trace);
                if (Input.Item == EGHHeldItem::Firearm)
                {
                    if (Plan.bEquipment) ApplyGun(Body,Pose,*Pawn,Input,Trace);
                }
                else if (Input.Item == EGHHeldItem::Sword || Input.Item == EGHHeldItem::Bow ||
                    (Plan.bEquipment && Input.Item != EGHHeldItem::Empty))
                    Tool.Apply(Body,Pose,Input,Trace);
                if (!Trace.ReactionClip.IsNone() && !Library.Blend(Body,Pose,Trace.ReactionClip,
                    Trace.ReactionPhase,Trace.ReactionWeight,0.f,FQuat::Identity,EClipMode::Reaction))
                    Trace.ReactionClip = NAME_None;
                // 受击和挥剑均已求值，剑光也要跟随最终修正后的刃口。
                SwordContact.Apply(Body,Pose,Input,Plan);
                // 最后整体翻转，让已求值的握点、装备和身体保持一致。
                AirJump.Apply(Body,Pose,Plan.Base == EBase::Travel ? Pawn->AirJumpAge() : -1.f,
                    Plan.Upper == EUpper::Free && Input.Item == EGHHeldItem::Empty,Trace);
                if (Input.Item == EGHHeldItem::Sword) Tool.TraceBlade(Body,Pose,Input,Trace);
                if (GH::Debug::Enabled() && Input.Item==EGHHeldItem::Empty && Input.Action.Frame.BeginMs>0 &&
                    (Input.Action.Frame.Motion==EGHMotion::Strike || Input.Action.Frame.Motion==EGHMotion::Heavy))
                    if (auto* Router = Body.GetWorld()->GetSubsystem<UGHImpactRouter>())
                    {
                        const int32 Hand = Body.GetBoneIndex(Input.Action.Frame.Combo==2 ? TEXT("hand_l") : TEXT("hand_r"));
                        if (Pose.IsValidIndex(Hand))
                        {
                            const FVector Point = Body.GetComponentTransform().TransformPosition(Pose[Hand].GetLocation());
                            Router->TraceContact(*Pawn,Input.Action,Point,Point);
                        }
                    }
                if (OnPose().IsBound()) OnPose().Broadcast(*Pawn,Input,Trace);
            }
        };
    }

    bool FExplorerSuit::Dress(ACharacter& Character)
    {
        if (Character.GetMesh()->GetSkeletalMeshAsset()) return true;
        auto* Adventurer = LoadObject<USkeletalMesh>(nullptr, TEXT("/Game/Characters/A6/SKM_A6.SKM_A6"));
        auto* Anim = LoadClass<UAnimInstance>(nullptr,
            TEXT("/Game/Characters/Mannequins/Anims/Unarmed/ABP_Unarmed.ABP_Unarmed_C"));
        if (!Adventurer || !Anim) return false;
        auto* Mesh = Character.GetMesh();
        Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Mesh->SetRelativeLocationAndRotation(FVector(0,0,-Character.GetCapsuleComponent()->GetScaledCapsuleHalfHeight()),
            FRotator(0,-90,0));
        Mesh->SetSkeletalMeshAsset(Adventurer);
        Mesh->SetAnimInstanceClass(Anim);
        auto Rig = MakeShared<FCharacterPose>();
        Rig->AirJump.Prepare(Character);
        CastChecked<UGHCharacterMesh>(Mesh)->AdjustPose.BindLambda([Rig]
            (USkeletalMeshComponent& Body, TArray<FTransform>& Pose)
        {
            Rig->Apply(Body,Pose);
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

        // 在背光面和洞内也保留沿当地重力投射的脚下接触阴影。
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
