#include "Animation/GHCombatPose.h"
#include "Planet/GHPlanetCharacter.h"
#include "Engine/World.h"
#include "Animation/GHAnimLibrary.h"
#include "Animation/AnimInstance.h"
#include "Components/SkeletalMeshComponent.h"
#include "Debug/GHDebug.h"
#include "Engine/SkeletalMesh.h"

namespace GH::Animation
{
    namespace
    {
        float Fade(float Age, float Length)
        {
            return Length > 0.f ? FMath::SmoothStep(0.f,Length,Age) : 1.f;
        }

        // 两条原片各按剑尖穿过正前方的帧切成四刀。蓄力只走到预备帧，松手后再接触。
        float SwordTime(const FGHActionFrame& Frame, float Phase, float Peak)
        {
            struct FCut { float First, Ready, Hit, Last; };
            static constexpr FCut Light[] = {
                {0,0,7.4f,13}, {13,13,21.45f,27}, {27,27,36.7f,42}, {42,42,47.45f,90}
            };
            static constexpr FCut Heavy[] = {
                {0,10,14.4f,21}, {21,29,34,42}, {42,50,53.7f,60}, {60,73,78.5f,130}
            };
            static_assert(UE_ARRAY_COUNT(Light) == GH::Melee::SwordSteps && UE_ARRAY_COUNT(Heavy) == GH::Melee::SwordSteps);
            const bool bLight = Frame.Motion == EGHMotion::Strike;
            const int32 Index = FMath::Clamp(int32(Frame.Combo),1,int32(GH::Melee::SwordSteps))-1;
            const FCut& Cut = bLight ? Light[Index] : Heavy[Index];
            const float End = bLight ? Light[GH::Melee::SwordSteps-1].Last : Heavy[GH::Melee::SwordSteps-1].Last;
            const float Start = FMath::Lerp(Cut.First,Cut.Ready,Frame.SwordWind/255.f);
            if (Frame.Motion == EGHMotion::Charge) return Start / End;
            const float Contact = FMath::Clamp(Peak,.01f,.99f);
            if (Phase < Contact) return FMath::Lerp(Start,Cut.Hit,Phase/Contact) / End;
            // 末刀有较长的回正段，先留出接触窗让剑刃完整切过，再加快收招。
            float Follow = (Phase-Contact)/(1.f-Contact);
            if (Frame.Combo == GH::Melee::SwordSteps) Follow *= .35f + .65f*Follow;
            return FMath::Lerp(Cut.Hit,Cut.Last,Follow) / End;
        }
    }

    float FCombatPose::ClipTime(float Phase, float Peak, float Contact)
    {
        if (Contact <= 0 || Contact >= 1 || Peak <= 0 || Peak >= 1) return Phase;
        return Phase < Peak ? Contact * Phase / Peak : Contact + (1 - Contact) * (Phase - Peak) / (1 - Peak);
    }

    // 把起招切向运到当前球面切平面。只旋转上身骨链，收招中放回步态朝向。
    FQuat FCombatPose::Facing(const USkeletalMeshComponent& Mesh, const FGHActionFrame& Frame, float Phase)
    {
        if (Frame.EndMs<=0 || Frame.DurationMs<=Frame.EndMs || Frame.StrikeDirection.IsNearlyZero() ||
            Frame.StrikeUp.IsNearlyZero()) return FQuat::Identity;
        const auto Transport = FQuat::FindBetweenNormals(Frame.StrikeUp.GetSafeNormal(),Mesh.GetUpVector());
        const FVector Aim = Mesh.GetComponentQuat().UnrotateVector(Transport.RotateVector(Frame.StrikeDirection));
        const double Weight = 1.-FMath::SmoothStep(float(Frame.EndMs)/Frame.DurationMs,1.f,Phase);
        return FQuat(FVector::UpVector,FMath::Atan2(-Aim.X,Aim.Y)*Weight);
    }

    FCombatPose::FSample FCombatPose::Sample(const FPoseInput& Input, const FPosePlan& Plan, const UWorld* World,
        FGHImpactPose Impact)
    {
        FSample S;
        const auto& View = Input.Action;
        const auto& Frame = View.Frame;
        const auto Read = [World](EGHParam Id) { return float(GH::Debug::Read(World,Id)); };
        const float Step = FMath::Max(0.f,Input.Delta * 1000.f);
        const bool bReset = Life != View.Life || Plan.Base != EBase::Travel;
        if (bReset)
        {
            LastMotion = EGHMotion::Idle;
            StopSequence = 0;
        }
        if (Plan.Base == EBase::Travel) S.Reaction = Impact.Back;
        Life = View.Life;
        if (Plan.Upper != EUpper::Combat)
        {
            LastMotion = EGHMotion::Idle;
            bFromLast = false;
            return S;
        }

        // 按住从抬手进入蓄力仍是同一次输入。续按、缓存和服务器回执不刷新起招参数。
        S.Motion = Frame.Motion == EGHMotion::Idle ? EGHMotion::Charge : Frame.Motion;
        const bool bWind = S.Motion == EGHMotion::Charge;
        const int32 Key = Frame.OriginPress ? Frame.OriginPress : Frame.Instance;
        const int64 Started = bWind && Frame.PressId ? Frame.PressedMs : Frame.StartedMs;
        const int32 Length = FMath::Max(0,bWind && Frame.PressId ? Frame.Timing.TimeoutMs : Frame.DurationMs);
        const float Now = float(bWind && View.HeldMs >= 0 ? View.HeldMs : View.AgeMs);
        bNewAction = Origin != Key || S.Motion != LastMotion || Combo != Frame.Combo;
        Combo = Frame.Combo;
        if (bNewAction)
        {
            bFromLast = LastMotion != EGHMotion::Idle;
            BlendMs = Read(EGHParam::AnimStrikeBlendMs);
            Peak = Read(EGHParam::AnimStrikePeak);
            Release = 0;
            GuardMs = Read(EGHParam::AnimGuardRaiseMs);
            CorrectionMs = Read(EGHParam::AnimCorrectionMs);
            CorrectLeft = Offset = 0;
        }
        else if (Started != Start || Length != Duration)
        {
            // 同招校正从上一帧实际采样的位置继续，越过动作末尾时直接服从新状态。
            CorrectLeft = FMath::Min(CorrectionMs,FMath::Max(0.f,Length - Now));
            Offset = Age + Step - Now;
        }
        // 远端网格可能隔数帧才更新一次，按动作时钟而非本帧 Delta 消耗纠偏预算。
        else CorrectLeft = FMath::Max(0.f,CorrectLeft - FMath::Max(0.f,Now - PreviousTime));
        PreviousTime = Now;

        LastMotion = S.Motion;
        Origin = Key;
        Start = Started;
        Duration = Length;
        const float PreviousAge = bNewAction ? 0.f : FMath::Min(Age,float(Length));
        Age = FMath::Clamp(Now + (CorrectLeft > 0 ? Offset * CorrectLeft / CorrectionMs : 0.f),PreviousAge,float(Length));
        if (Frame.BeginMs>0 && Frame.BeginMs<Length && !bWind)
        {
            Peak = float(Frame.BeginMs)/Length;
            // 只消费匹配这次出手的确认。停留太晚时缩短，让最后一帧仍然回到权威相位。
            if (Impact.Sequence>StopSequence && Impact.StopMs>0 && Now<Length)
            {
                StopSequence = Impact.Sequence;
                Freeze = FMath::Max(PreviousAge,float(Frame.BeginMs));
                Release = Now+FMath::Min(Impact.StopMs,.5f*(Length-Now));
            }
            if (Release>0 && Length>Release)
            {
                const float T = FMath::Clamp((Now-Release)/(Length-Release),0.f,1.f);
                Age = FMath::Max(PreviousAge,FMath::Lerp(Freeze,float(Length),T));
            }
        }
        S.Phase = Length > 0 ? Age / Length : 0.f;
        const float Blend = FMath::Min(BlendMs,Length * .5f);
        S.Weight = Fade(Age,Blend);
        const float Out = Fade(Length - Age,Blend);
        if (S.Motion == EGHMotion::Guard)
        {
            const float Up = Frame.ParryMs > 0 ? FMath::Min(GuardMs,float(Frame.ParryMs)) : GuardMs;
            S.Weight = Fade(Age,FMath::Min(Up,Length * .5f));
            S.Guard = Out;
            return S;
        }
        if (bWind)
        {
            S.Coil = .15f + .85f * Fade(Age,float(Frame.Timing.HeavyMs));
            return S;
        }
        if (S.Motion == EGHMotion::MultiHit)
        {
            // 两个峰各自对准本次启动快照，打断后由选择器撤销整个上身层。
            const float Middle = (Frame.First.Y + Frame.Second.X) * .5f;
            S.bLeft = Age >= Middle;
            const FIntPoint Window = S.bLeft ? Frame.Second : Frame.First;
            const float Begin = S.bLeft ? Middle : 0.f;
            const float End = S.bLeft ? Length : Middle;
            S.Reach = Fade(Age - Begin,Window.X - Begin) * Fade(End - Age,End - Window.Y);
        }
        else
        {
            if (S.Motion == EGHMotion::Strike)
            {
                S.bLeft = Frame.Combo == 2;
                S.bThird = Frame.Combo == 3;
                static const FName Clips[] = {TEXT("Strike1"), TEXT("Strike2"), TEXT("Strike3")};
                S.Clip = Clips[S.bLeft ? 1 : S.bThird ? 2 : 0];
            }
            else if (S.Motion == EGHMotion::Heavy)
            {
                static const FName Heavy(TEXT("Heavy"));
                S.Clip = Heavy;
                S.Coil = 1.f - Fade(S.Phase,Peak);
            }
            S.Reach = Fade(S.Phase,Peak) * Fade(1.f - S.Phase,1.f - Peak);
        }
        S.Reach *= Read(EGHParam::StrikeReach);
        S.Out = Out;
        return S;
    }

    void FCombatPose::Cache(USkeletalMesh& Asset, const FBoneContainer& Required)
    {
        Skeleton = &Asset;
        BonesSerial = Required.GetSerialNumber();
        bFromLast = false;
        Upper.Reset();
        const auto& Bones = Asset.GetRefSkeleton();
        const int32 Spine = Bones.FindBoneIndex(TEXT("spine_01"));
        if (Spine <= 0 || !Required.Contains(Spine)) return;
        Upper.Reserve(Bones.GetNum());
        for (int32 I = Spine; I < Bones.GetNum(); ++I)
        {
            if (!Required.Contains(I) || (I != Spine && !Bones.BoneIsChildOf(I,Spine))) continue;
            const FName Name = Bones.GetBoneName(I);
            EJoint Joint = EJoint::Other;
            if (I == Spine) Joint = EJoint::Spine;
            else if (Name == TEXT("neck_01")) Joint = EJoint::Neck;
            else if (Name == TEXT("upperarm_l")) Joint = EJoint::UpperL;
            else if (Name == TEXT("upperarm_r")) Joint = EJoint::UpperR;
            else if (Name == TEXT("lowerarm_l")) Joint = EJoint::LowerL;
            else if (Name == TEXT("lowerarm_r")) Joint = EJoint::LowerR;
            Upper.Add(FBone{I,Bones.GetParentIndex(I),Joint});
        }
    }

    // Quinn 在组件空间沿 +Y 朝前。仅对上身施加局部修正，球面朝向由组件处理。
    void FCombatPose::Rotate(FTransform& Transform, EJoint Joint, const FSample& S)
    {
        const bool bDash = S.Motion == EGHMotion::Dash;
        const bool bHeavy = S.Motion == EGHMotion::Heavy;
        const double Reach = S.Reach, Coil = S.Coil, Guard = S.Guard;
        const double Twist = (S.bLeft ? -1. : 1.) * (Coil * 35. - Reach * (bDash ? 0. : S.bThird ? 39. : 24.));
        double Pitch = 0., Yaw = 0.;
        if (Joint == EJoint::Spine)
        {
            Pitch = Coil * 9. - Reach * (bDash ? 28. : bHeavy ? 24. : 10.) - Guard * 10.;
            Yaw = Twist;
        }
        else if (Joint == EJoint::Neck) Yaw = -Twist * .8;
        else
        {
            const bool bLeft = Joint == EJoint::UpperL || Joint == EJoint::LowerL;
            const bool bPunch = bLeft == S.bLeft || bHeavy;
            if (Joint == EJoint::UpperL || Joint == EJoint::UpperR)
            {
                Pitch = (bDash ? -Reach * 30. : Reach * (bPunch ? 81. : 23.)) + Coil * 47. + Guard * 46.;
                Yaw = (bLeft ? -1. : 1.) * (Coil * 28. - Reach * 13. + Guard * 22.);
            }
            else Pitch = Coil * 81. + Reach * (bPunch ? 6. : 52.) + Guard * 98.;
        }
        const FQuat Turn = FQuat(FVector::UpVector,FMath::DegreesToRadians(Yaw)) *
            FQuat(FVector::ForwardVector,FMath::DegreesToRadians(Pitch));
        Transform.SetRotation((Turn * Transform.GetRotation()).GetNormalized());
    }

    void FCombatPose::Apply(USkeletalMeshComponent& Mesh, TArray<FTransform>& Pose, const FPoseInput& Input,
        const FPosePlan& Plan, FAnimLibrary& Library, FPoseTrace& Trace)
    {
        const bool bActive = Plan.Upper == EUpper::Combat;
        const auto& Frame = Input.Action.Frame;
        const bool bStrike = bActive && (Frame.Motion==EGHMotion::Strike || Frame.Motion==EGHMotion::Heavy);
        FGHImpactPose Impact;
        if (auto* Pawn = Cast<AGHPlanetCharacter>(Mesh.GetOwner()))
            if (auto* Router = Mesh.GetWorld()->GetSubsystem<UGHImpactRouter>())
                Impact = Router->Pose(*Pawn,Input.Action,bStrike);
        if (Plan.Base!=EBase::Travel) Impact = {};
        if (!Impact.ReactionClip.IsNone() && Library.Has(Impact.ReactionClip))
        {
            // 受击在武器握姿求解之后叠加，避免手臂被重新固定。缺片仍可用原来的后仰。
            Trace.ReactionClip = Impact.ReactionClip;
            Trace.ReactionPhase = Impact.ReactionPhase;
            Trace.ReactionWeight = Impact.ReactionWeight;
            Impact.Back = Impact.Side = 0.f;
        }
        FSample S = Sample(Input,Plan,Mesh.GetWorld(),Impact);
        if (!bActive && S.Reaction == 0.f && Impact.Side == 0.f) return;
        auto* Asset = Mesh.GetSkeletalMeshAsset();
        auto* Anim = Mesh.GetAnimInstance();
        if (!Asset || !Anim || !Anim->GetRequiredBones().IsValid() || Asset->GetRefSkeleton().GetNum() != Pose.Num())
        {
            bFromLast = false;
            Trace.Reason = TEXT("InvalidSkeleton");
            return;
        }
        const auto& Required = Anim->GetRequiredBones();
        if (Skeleton.Get() != Asset || BonesSerial != Required.GetSerialNumber()) Cache(*Asset,Required);
        if (Upper.IsEmpty())
        {
            Trace.Reason = TEXT("MissingSpine");
            return;
        }
        if (bActive)
        {
            bFromLast = bFromLast && S.Weight < 1.f;
            Trace.Weight = S.Weight * S.Out;
            Trace.StrikeBlendMs = BlendMs;
            Trace.StrikePeak = Peak;
            Trace.GuardRaiseMs = GuardMs;
            Trace.Phase = S.Phase;
            Trace.CorrectionMs = Age - float(Input.Action.AgeMs);
            const float Weight = bFromLast ? S.Out : Trace.Weight;
            const bool bSword = Input.Item == EGHHeldItem::Sword &&
                ((bStrike && Frame.bSword) || Frame.Motion == EGHMotion::Charge);
            if (bSword) S.Clip = Frame.Motion == EGHMotion::Strike ? TEXT("SwordRegular") : TEXT("SwordHeavy");
            const float Time = bSword ? SwordTime(Frame,S.Phase,Peak) : ClipTime(S.Phase,Peak,Library.Contact(S.Clip));
            const float Legs = bSword && Input.bLegs ? 1.f-FMath::SmoothStep(0.f,100.f,Input.Speed) : 0.f;
            if (!S.Clip.IsNone() && Library.Blend(Mesh,Pose,S.Clip,Time,Weight,Legs,FQuat::Identity,
                bSword ? EClipMode::Weapon : EClipMode::Local))
            {
                Trace.bSwordSequence = bSword;
                Trace.Clip = S.Clip;
                S.Reach = S.Coil = 0;
            }
            else
            {
                Trace.Clip = TEXT("ProceduralCombat");
                if (!S.Clip.IsNone()) Trace.Reason = TEXT("MissingCombatClip");
                S.Reach *= Weight;
                S.Coil *= Weight;
                S.Guard *= Weight;
            }
        }
        // 先逆序转成局部变换，前向恢复时父骨已更新。过渡缓存不含受击增量。
        const float Reaction = S.Reaction;
        S.Reaction = 0;
        for (int32 I = Upper.Num() - 1; I >= 0; --I)
        {
            const auto& Link = Upper[I];
            Pose[Link.Index] = Pose[Link.Index].GetRelativeTransform(Pose[Link.Parent]);
        }
        for (auto& Link : Upper)
        {
            auto& Bone = Pose[Link.Index];
            const auto& Parent = Pose[Link.Parent];
            if (bActive)
            {
                if (bNewAction && bFromLast) Link.From = Link.Last;
                if (Link.Joint != EJoint::Other && (S.Reach != 0 || S.Coil != 0 || S.Guard != 0))
                {
                    FTransform Rotated = Bone * Parent;
                    Rotate(Rotated,Link.Joint,S);
                    Bone = Rotated.GetRelativeTransform(Parent);
                }
                if (bFromLast) Link.Last.Blend(Link.From,Bone,S.Weight);
                else Link.Last = Bone;
                Bone = Link.Last;
            }
            Bone = Bone * Parent;
            if (Link.Joint == EJoint::Spine)
            {
                const FQuat Face = bStrike ? Facing(Mesh,Frame,S.Phase) : FQuat::Identity;
                const FQuat Back(FVector::ForwardVector,FMath::DegreesToRadians(30.f*Reaction));
                const FQuat Side(FVector::RightVector,FMath::DegreesToRadians(30.f*Impact.Side));
                Bone.SetRotation((Back*Side*Face*Bone.GetRotation()).GetNormalized());
            }
        }
    }
}
