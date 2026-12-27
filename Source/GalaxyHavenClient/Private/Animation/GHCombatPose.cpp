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

        // 仅在出刀后采样连招。每一刀的剑尖通过正前方时对齐命中窗口。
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
            const float Contact = FMath::Clamp(Peak,.01f,.99f);
            if (Phase < Contact) return FMath::Lerp(Start,Cut.Hit,Phase/Contact) / End;
            // 末刀有较长的回正段，先留出接触窗让剑刃完整切过，再加快收招。
            float Follow = (Phase-Contact)/(1.f-Contact);
            if (Frame.Combo == GH::Melee::SwordSteps)
            {
                // 重击末刀在第 84～98 帧长时间压剑。压缩这段停留，把时间还给起身收剑。
                const float Press = bLight ? 0.f : .22f*FMath::SmoothStep(.10f,.40f,Follow)*
                    (1.f-FMath::SmoothStep(.42f,1.f,Follow));
                Follow = Follow*(.35f+.65f*Follow)+Press;
            }
            else Follow *= 2.f-Follow;
            return FMath::Lerp(Cut.Hit,Cut.Last,Follow) / End;
        }
    }

    float FCombatPose::ClipTime(float Phase, float Peak, float Contact)
    {
        if (Contact <= 0 || Contact >= 1 || Peak <= 0 || Peak >= 1) return Phase;
        return Phase < Peak ? Contact * Phase / Peak : Contact + (1 - Contact) * (Phase - Peak) / (1 - Peak);
    }

    // 把起招切向运到当前球面切平面。整身围绕骨盆转向，收招中放回移动朝向。
    FQuat FCombatPose::Facing(const USkeletalMeshComponent& Mesh, const FGHActionFrame& Frame, float Phase)
    {
        if (Frame.EndMs<=0 || Frame.DurationMs<=Frame.EndMs || Frame.StrikeDirection.IsNearlyZero() ||
            Frame.StrikeUp.IsNearlyZero()) return FQuat::Identity;
        const FVector Aim = Mesh.GetComponentQuat().UnrotateVector(Frame.StrikeForward(Mesh.GetUpVector()));
        const float Recover = FMath::Min(float(Frame.DurationMs),Frame.EndMs+100.f);
        const double Weight = 1.-FMath::SmoothStep(float(Frame.EndMs),Recover,Phase*Frame.DurationMs);
        const double Limit = FMath::DegreesToRadians(65.);
        const double Angle = FMath::Clamp(FMath::Atan2(-Aim.X,Aim.Y),-Limit,Limit) * Fade(Phase,.15f);
        return FQuat(FVector::UpVector,Angle*Weight);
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
            Stride = FVector::ZeroVector;
            StepPhase = 0.;
        }
        if (Plan.Base == EBase::Travel) S.Reaction = Impact.Back;
        Life = View.Life;
        if (Plan.Upper != EUpper::Combat)
        {
            LastMotion = EGHMotion::Idle;
            bFromLast = false;
            return S;
        }

        // 持剑从按下到松手只有一个蓄力动作，跨过长按门槛或接招截止都不换姿态。
        S.Motion = Frame.Motion == EGHMotion::Idle ? EGHMotion::Charge : Frame.Motion;
        const bool bWind = S.Motion == EGHMotion::Charge;
        const bool bSwordHold = bWind && Input.Item == EGHHeldItem::Sword;
        const bool bPrepare = Frame.Motion == EGHMotion::Idle && !bSwordHold;
        S.Step = bSwordHold ? 0 : bPrepare ? View.NextLightStep : Frame.Combo;
        const int32 Key = Frame.OriginPress ? Frame.OriginPress : Frame.Instance;
        const int64 Started = bWind && Frame.PressId ? Frame.PressedMs : Frame.StartedMs;
        const int32 Length = bWind && Frame.PressId ? MAX_int32 : FMath::Max(0,Frame.DurationMs);
        const float Now = float(bWind && View.HeldMs >= 0 ? View.HeldMs : View.AgeMs);
        bNewAction = Origin != Key || S.Motion != LastMotion || (!bWind && Combo != S.Step);
        bNewBlend = bNewAction || bPrepare != bPreparing || Combo != S.Step;
        if (bNewBlend)
        {
            bFromLast = LastMotion != EGHMotion::Idle;
            // 只有同一按压的同一段能接续预备帧，缓存出招不能继承上一刀的进度。
            const bool bContinue = bPreparing ? S.Motion == EGHMotion::Strike && Combo == S.Step :
                S.Motion == EGHMotion::Heavy;
            if (LastMotion != EGHMotion::Charge || Origin != Key || !bContinue) WindFraction = 0.f;
            BlendStart = bFromLast ? FMath::Max(0.f,Now-Step) : 0.f;
            BlendMs = Read(EGHParam::AnimStrikeBlendMs);
            // 从上一招的实际收势进入下一次蓄力，不重置已积累的按压时间。
            if (bWind && !bPrepare && bFromLast && BlendMs > 0.f)
                BlendMs = FMath::Max(BlendMs, bNewAction || bPreparing ? 95.f : 145.f);
            if (S.Motion == EGHMotion::Heavy && bFromLast && BlendMs > 0.f)
                BlendMs = FMath::Max(BlendMs,95.f);
            if (Input.Item == EGHHeldItem::Sword && BlendMs > 0.f)
                BlendMs = FMath::Max(BlendMs,bWind ? 135.f : S.Motion == EGHMotion::Heavy ? 120.f : 85.f);
            Peak = Read(EGHParam::AnimStrikePeak);
            Release = 0;
            GuardMs = Read(EGHParam::AnimGuardRaiseMs);
            CorrectionMs = Read(EGHParam::AnimCorrectionMs);
            CorrectLeft = Offset = 0;
        }
        else if (Started != Start || Length != Duration)
        {
            // 同招校正从上一帧实际采样的位置继续，越过动作末尾时直接服从新状态。
            Offset = Age + Step - Now;
            // 校正量大于纠偏时长时，固定时长插值会把动画停在原地等服务器追上。
            const float Window = CorrectionMs > 0.f ? FMath::Max(CorrectionMs,2.f*FMath::Abs(Offset)) : 0.f;
            CorrectLeft = CorrectDuration = FMath::Min(Window,FMath::Max(0.f,Length-Now));
        }
        // 远端网格可能隔数帧才更新一次，按动作时钟而非本帧 Delta 消耗纠偏预算。
        else CorrectLeft = FMath::Max(0.f,CorrectLeft - FMath::Max(0.f,Now - PreviousTime));
        PreviousTime = Now;

        LastMotion = S.Motion;
        bPreparing = bPrepare;
        Combo = S.Step;
        Origin = Key;
        Start = Started;
        Duration = Length;
        const float PreviousAge = bNewAction ? 0.f : FMath::Min(Age,float(Length));
        Age = FMath::Clamp(Now + (CorrectLeft > 0 ? Offset * CorrectLeft / CorrectDuration : 0.f),PreviousAge,float(Length));
        if (Frame.BeginMs>0 && Frame.BeginMs<Length && !bWind)
        {
            Peak = float(Frame.BeginMs)/Length;
            // 只消费匹配这次出手的确认。停留太晚时缩短，让最后一帧仍然回到权威相位。
            if (Impact.Sequence>StopSequence && Impact.StopMs>0 && Now<Frame.EndMs)
            {
                StopSequence = Impact.Sequence;
                Freeze = FMath::Max(Age,float(Frame.BeginMs));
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
        // 远端或排队接招可能在动作中途才收到，仍从上一帧混入，最迟在接触时完成。
        const float In = Frame.BeginMs > 0 ? FMath::Clamp(Frame.BeginMs-BlendStart,0.f,Blend) : Blend;
        S.Weight = Fade(Age-BlendStart,In);
        // 收招允许更长的回正，不改变下一击启动和实际命中的时刻。
        const bool bSwordCut = Frame.bSword && (S.Motion == EGHMotion::Strike || S.Motion == EGHMotion::Heavy);
        const float Recover = bSwordCut && Blend > 0.f ?
            FMath::Min(FMath::Max(Blend,Frame.Motion == EGHMotion::Heavy ? 165.f : 130.f),
                float(FMath::Max(0,Length-Frame.EndMs))) : Blend;
        const float Out = Fade(Length - Age,Recover);
        if (S.Motion == EGHMotion::Guard)
        {
            if (Frame.bSword) S.Clip = TEXT("KnightSword");
            const float Up = Frame.ParryMs > 0 ? FMath::Min(GuardMs,float(Frame.ParryMs)) : GuardMs;
            S.Weight = Fade(Age,FMath::Min(Up,Length * .5f));
            S.Guard = Out;
            return S;
        }
        if (bPrepare || S.Motion == EGHMotion::Strike)
        {
            S.bLeft = S.Step == 2;
            S.bThird = S.Step == 3;
            // 第三段收尾复用右拳，缩短它的起手。
            S.Clip = S.bLeft ? TEXT("Strike2") : TEXT("Strike1");
        }
        if (bWind)
        {
            S.Coil = .15f + .85f * Fade(Age,float(Frame.Timing.HeavyMs));
            S.Phase = FMath::Min(1.f,Age / Frame.Timing.FullMs);
            if (bPrepare)
            {
                const float T = FMath::Clamp(Age / FMath::Max(1.f,float(Frame.Timing.LightMs)),0.f,1.f);
                WindFraction = .4f * T * (2.f-T);
            }
            else
            {
                const float Hold = FMath::Max(0.f,Age-Frame.Timing.LightMs);
                S.Breath = Fade(Hold,320.f) * FMath::Sin(Hold * (2.f*UE_PI / 1650.f));
                if (bSwordHold)
                {
                    S.Clip = TEXT("SwordCharge");
                    S.Coil = .16f * Fade(Age,float(Frame.Timing.LightMs)) + .84f * Fade(Hold,235.f);
                    WindFraction = 0.f;
                    return S;
                }
                S.Coil += .025f * S.Breath;
                WindFraction = (.5f + .025f*S.Breath) * Fade(Age,float(Frame.Timing.HeavyMs));
                S.Clip = TEXT("Heavy");
            }
            return S;
        }
        if (S.Motion == EGHMotion::MultiHit)
        {
            // 两个峰各自对准本次启动快照，打断后由选择器撤销整套动作。
            const float Middle = (Frame.First.Y + Frame.Second.X) * .5f;
            S.bLeft = Age >= Middle;
            const FIntPoint Window = S.bLeft ? Frame.Second : Frame.First;
            const float Begin = S.bLeft ? Middle : 0.f;
            const float End = S.bLeft ? Length : Middle;
            S.Reach = Fade(Age - Begin,Window.X - Begin) * Fade(End - Age,End - Window.Y);
        }
        else
        {
            if (S.Motion == EGHMotion::Heavy)
            {
                static const FName Heavy(TEXT("Heavy"));
                S.Clip = Heavy;
                S.Coil = 1.f - Fade(S.Phase,Peak);
            }
            S.Reach = Fade(S.Phase,Peak) * Fade(1.f - S.Phase,1.f - Peak);
        }
        S.Reach *= Read(EGHParam::StrikeReach);
        // 已按下下一招时直接从本刀的收势过渡，避免先回待机再抬手。
        const bool bNext = Frame.PressId || (bSwordCut && Frame.QueuedId);
        S.Out = bNext && (S.Motion == EGHMotion::Strike || S.Motion == EGHMotion::Heavy) ? 1.f : Out;
        return S;
    }

    void FCombatPose::Cache(USkeletalMesh& Asset, const FBoneContainer& Required, bool bWithLegs)
    {
        Skeleton = &Asset;
        BonesSerial = Required.GetSerialNumber();
        bFromLast = false;
        bFullBody = bWithLegs;
        Links.Reset();
        const auto& Bones = Asset.GetRefSkeleton();
        const int32 Spine = Bones.FindBoneIndex(TEXT("spine_01"));
        if (Spine <= 0 || !Required.Contains(Spine)) return;
        const int32 Root = bWithLegs ? Bones.GetParentIndex(Spine) : Spine;
        if (Root <= 0 || !Required.Contains(Root)) return;
        Links.Reserve(Bones.GetNum());
        for (int32 I = Root; I < Bones.GetNum(); ++I)
        {
            if (!Required.Contains(I) || (I != Root && !Bones.BoneIsChildOf(I,Root))) continue;
            const FName Name = Bones.GetBoneName(I);
            EJoint Joint = EJoint::Other;
            if (I == Spine) Joint = EJoint::Spine;
            else if (Name == TEXT("neck_01")) Joint = EJoint::Neck;
            else if (Name == TEXT("upperarm_l")) Joint = EJoint::UpperL;
            else if (Name == TEXT("upperarm_r")) Joint = EJoint::UpperR;
            else if (Name == TEXT("lowerarm_l")) Joint = EJoint::LowerL;
            else if (Name == TEXT("lowerarm_r")) Joint = EJoint::LowerR;
            Links.Add(FBone{I,Bones.GetParentIndex(I),Joint});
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
        const bool bMelee = bActive && Frame.Motion != EGHMotion::Dash;
        const bool bStrike = bActive && (Frame.Motion==EGHMotion::Strike || Frame.Motion==EGHMotion::Heavy);
        FGHImpactPose Impact;
        if (auto* Pawn = Cast<AGHPlanetCharacter>(Mesh.GetOwner()))
            if (auto* Router = Mesh.GetWorld()->GetSubsystem<UGHImpactRouter>())
                Impact = Router->Pose(*Pawn,Input.Action,bStrike);
        if (Plan.Base!=EBase::Travel) Impact = {};
        if (bMelee)
        {
            // 近战期间保留命中停顿，避免局部受击层把腰肩从整套动作中拉开。
            Impact.Back = Impact.Side = 0.f;
        }
        else if (!Impact.ReactionClip.IsNone() && Library.Has(Impact.ReactionClip))
        {
            // 受击在武器握姿求解之后叠加，避免手臂被重新固定。缺片仍可用原来的后仰。
            Trace.ReactionClip = Impact.ReactionClip;
            Trace.ReactionPhase = Impact.ReactionPhase;
            Trace.ReactionWeight = Impact.ReactionWeight;
            Impact.Back = Impact.Side = 0.f;
        }
        // 松开格挡或主动取消蓄力没有收招原片，用最后一帧完整姿势过渡回持剑步态。
        if (Plan.Upper != EUpper::Free || Plan.Base != EBase::Travel || Input.Item != EGHHeldItem::Sword ||
            Life != Input.Action.Life || !bFullBody || !Impact.ReactionClip.IsNone()) ReturnLeft = 0.f;
        else if (LastMotion == EGHMotion::Charge || LastMotion == EGHMotion::Guard) ReturnLeft = .16f;
        ReturnLeft = FMath::Max(0.f,ReturnLeft-Input.Delta);
        FSample S = Sample(Input,Plan,Mesh.GetWorld(),Impact);
        if (!bActive && ReturnLeft == 0.f && S.Reaction == 0.f && Impact.Side == 0.f) return;
        auto* Asset = Mesh.GetSkeletalMeshAsset();
        auto* Anim = Mesh.GetAnimInstance();
        if (!Asset || !Anim || !Anim->GetRequiredBones().IsValid() || Asset->GetRefSkeleton().GetNum() != Pose.Num())
        {
            bFromLast = false;
            Trace.Reason = TEXT("InvalidSkeleton");
            return;
        }
        const auto& Required = Anim->GetRequiredBones();
        // 近战从骨盆开始缓存，移动和站定共用同一套骨链。
        const bool bWhole = bMelee || ReturnLeft > 0.f;
        if (Skeleton.Get() != Asset || BonesSerial != Required.GetSerialNumber() || bFullBody != bWhole)
        {
            ReturnLeft = 0.f;
            Cache(*Asset,Required,bWhole);
        }
        if (Links.IsEmpty())
        {
            Trace.Reason = TEXT("MissingSpine");
            return;
        }
        const bool bSwordStance = Input.Item == EGHHeldItem::Sword &&
            (S.Motion == EGHMotion::Charge || (S.Motion == EGHMotion::Guard && Frame.bSword));
        if (bSwordStance && Input.bLegs && Mesh.GetOwner())
        {
            // 用球面切平面上的实际移动距离推进步伐。后退和横移只改变步向，仍保持持剑朝向。
            const FVector Local = Mesh.GetComponentQuat().UnrotateVector(Mesh.GetOwner()->GetVelocity());
            const double Speed = Local.Size2D();
            const double Amount = FMath::SmoothStep(8.,155.,Speed);
            Stride = FMath::VInterpTo(Stride,Local.GetSafeNormal2D()*Amount,Input.Delta,14.);
            const double Rate = FMath::Min(2.8,Speed/FMath::Lerp(55.,106.,Amount));
            StepPhase = FMath::Fmod(StepPhase+Rate*Input.Delta*2.*UE_PI,2.*UE_PI);
        }
        else Stride = FVector::ZeroVector;
        float StanceWeight = 0.f;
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
            const bool bSword = Input.Item == EGHHeldItem::Sword && bStrike && Frame.bSword;
            if (bSword) S.Clip = Frame.Motion == EGHMotion::Strike ? TEXT("SwordRegular") : TEXT("SwordHeavy");
            const float Contact = Library.Contact(S.Clip);
            float Time = bSword ? SwordTime(Frame,S.Phase,Peak) : ClipTime(S.Phase,Peak,Contact);
            if (Input.Item == EGHHeldItem::Empty && Contact > 0.f)
            {
                const float Ready = Contact * FMath::Max(WindFraction,S.bThird ? .25f : 0.f);
                if (S.Motion == EGHMotion::Charge) Time = Ready;
                else if (Time < Contact) Time = FMath::Lerp(Ready,Contact,Time / Contact);
            }
            if (bSwordStance)
            {
                StanceWeight = Weight;
                Trace.bSwordSequence = true;
                Trace.Weight = Weight;
                Trace.Clip = S.Clip;
            }
            else if (!S.Clip.IsNone() && Library.Blend(Mesh,Pose,S.Clip,Time,Weight,1.f,FQuat::Identity,EClipMode::FullBody))
            {
                Trace.bSwordSequence = bSword;
                if (bSword) Trace.Weight = Weight;
                Trace.Clip = S.Clip;
                S.Reach = 0;
                S.Coil = 0.f;
            }
            else
            {
                Trace.Clip = TEXT("ProceduralCombat");
                if (!S.Clip.IsNone()) Trace.Reason = TEXT("MissingCombatClip");
                if (bMelee) StanceWeight = Weight;
                S.Reach *= Weight;
                S.Coil *= Weight;
                S.Guard *= Weight;
            }
        }
        // 收回格挡或蓄力时，剑刃与手臂使用同一个过渡权重。
        else if (ReturnLeft > 0.f) Trace.Weight = Fade(ReturnLeft,.16f);
        // 先逆序转成局部变换，前向恢复时父骨已更新。过渡缓存不含受击增量。
        const float Reaction = S.Reaction;
        S.Reaction = 0;
        for (int32 I = Links.Num() - 1; I >= 0; --I)
        {
            const auto& Link = Links[I];
            Pose[Link.Index] = Pose[Link.Index].GetRelativeTransform(Pose[Link.Parent]);
        }
        if (StanceWeight > 0.f)
            ApplyStance(Asset->GetRefSkeleton(),Pose,StanceWeight,S,bSwordStance);
        if (bSwordStance) S.Coil = S.Guard = 0.f;
        for (auto& Link : Links)
        {
            auto& Bone = Pose[Link.Index];
            const auto& Parent = Pose[Link.Parent];
            if (bActive)
            {
                if (bNewBlend && bFromLast) Link.From = Link.Last;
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
            else if (ReturnLeft > 0.f) Bone.BlendWith(Link.Last,Trace.Weight);
            Bone = Bone * Parent;
            if (bStrike && Link.Index == Links[0].Index)
                Bone.SetRotation((Facing(Mesh,Frame,S.Phase)*Bone.GetRotation()).GetNormalized());
            else if (Link.Joint == EJoint::Spine && (Reaction != 0.f || Impact.Side != 0.f))
            {
                const FQuat Back(FVector::ForwardVector,FMath::DegreesToRadians(30.f*Reaction));
                const FQuat Side(FVector::RightVector,FMath::DegreesToRadians(30.f*Impact.Side));
                Bone.SetRotation((Back*Side*Bone.GetRotation()).GetNormalized());
            }
        }
    }
}
