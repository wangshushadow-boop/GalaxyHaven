#include "Animation/GHCombatPose.h"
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
    }

    float FCombatPose::ClipTime(float Phase, float Peak, float Contact)
    {
        if (Contact <= 0 || Contact >= 1 || Peak <= 0 || Peak >= 1) return Phase;
        return Phase < Peak ? Contact * Phase / Peak : Contact + (1 - Contact) * (Phase - Peak) / (1 - Peak);
    }

    FCombatPose::FSample FCombatPose::Sample(const FPoseInput& Input, const FPosePlan& Plan, const UWorld* World)
    {
        FSample S;
        const auto& View = Input.Action;
        const auto& Frame = View.Frame;
        const auto Read = [World](EGHParam Id) { return float(GH::Debug::Read(World,Id)); };
        const float Step = FMath::Max(0.f,Input.Delta * 1000.f);
        const bool bReset = Life != View.Life || Plan.Base != EBase::Travel;
        if (bReset)
        {
            ReactLeft = 0;
            LastMotion = EGHMotion::Idle;
        }
        else
        {
            // 训练反击看已确认轮次。野兽咬击只在实际扣血后后仰，初次同步不补播。
            const auto& Hit = Input.Counter;
            const bool bCounter = Hit.Volley > 0 && Hit.Volley != Volley;
            if (bCounter || Input.Health < Health)
            {
                ReactScale = 1.f;
                if (bCounter)
                {
                    if (Hit.Outcome == EGHDefenseOutcome::Parried) ReactScale = -.5f;
                    else if (Hit.Outcome == EGHDefenseOutcome::Blocked) ReactScale = .5f;
                    else if (Hit.Outcome == EGHDefenseOutcome::GuardBroken || Hit.bStaggered) ReactScale = 1.5f;
                    else if (!Hit.Applied) ReactScale = 0.f;
                }
                ReactLeft = ReactMs = Read(EGHParam::AnimReactMs);
            }
            ReactLeft = FMath::Max(0.f,ReactLeft - Step);
            if (ReactLeft > 0.f)
                S.Reaction = FMath::Sin(UE_PI * ReactLeft / ReactMs) * ReactScale * Read(EGHParam::AnimReactWeight);
        }
        Life = View.Life;
        Health = Input.Health;
        Volley = Input.Counter.Volley;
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
        bNewAction = Origin != Key || S.Motion != LastMotion ||
            (S.Motion == EGHMotion::Strike && Combo != Frame.Combo);
        Combo = Frame.Combo;
        if (bNewAction)
        {
            bFromLast = LastMotion != EGHMotion::Idle;
            BlendMs = Read(EGHParam::AnimStrikeBlendMs);
            Peak = Read(EGHParam::AnimStrikePeak);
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
        Age = FMath::Clamp(Now + (CorrectLeft > 0 ? Offset * CorrectLeft / CorrectionMs : 0.f),0.f,float(Length));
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
            Pitch = Coil * 9. - Reach * (bDash ? 28. : bHeavy ? 24. : 10.) - Guard * 10. + S.Reaction * 30.;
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
        FSample S = Sample(Input,Plan,Mesh.GetWorld());
        const bool bActive = Plan.Upper == EUpper::Combat;
        if (!bActive && S.Reaction == 0.f) return;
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
            if (!S.Clip.IsNone() && Library.Blend(Mesh,Pose,S.Clip,
                ClipTime(S.Phase,Peak,Library.Contact(S.Clip)),Weight,0.f))
            {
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
            if (Link.Joint == EJoint::Spine && Reaction != 0)
            {
                FSample Hit;
                Hit.Reaction = Reaction;
                Rotate(Bone,Link.Joint,Hit);
            }
        }
    }
}
