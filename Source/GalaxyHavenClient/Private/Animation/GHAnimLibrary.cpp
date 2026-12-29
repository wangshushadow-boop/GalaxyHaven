#include "Animation/GHAnimLibrary.h"
#include "Animation/AnimInstance.h"
#include "Animation/AnimSequence.h"
#include "Animation/AttributesRuntime.h"
#include "AnimationRuntime.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Misc/CommandLine.h"
#include "Misc/PackageName.h"

namespace GH::Animation
{
    FAnimLibrary::FAnimLibrary()
    {
#if WITH_DEV_AUTOMATION_TESTS
        if (FParse::Param(FCommandLine::Get(),TEXT("GHNoPoseClips"))) return;
#endif
        static constexpr struct FEntry
        {
            const TCHAR* Name;
            const TCHAR* Package;
            float Peak;
            float In, Out;
            bool bAllowLegs;
            bool bLoop;
        } Entries[] = {
#include "Animation/GHAnimMap.inl"
            {TEXT("WalkForward"),TEXT("/Game/Characters/Mannequins/Anims/Unarmed/Walk/MF_Unarmed_Walk_Fwd"),-1.f,0.f,0.f,true,true},
            {TEXT("JogForward"),TEXT("/Game/Characters/Mannequins/Anims/Unarmed/Jog/MF_Unarmed_Jog_Fwd"),-1.f,0.f,0.f,true,true},
            {TEXT("RifleReady"),TEXT("/Game/Characters/Mannequins/Anims/Firearms/GH_Rifle_Ready"),-1.f,0.f,0.f,false,true},
            {TEXT("RifleAim"),TEXT("/Game/Characters/Mannequins/Anims/Firearms/GH_Rifle_Aim"),-1.f,0.f,0.f,false,true},
            {TEXT("RifleFire"),TEXT("/Game/Characters/Mannequins/Anims/Firearms/GH_Rifle_Fire"),-1.f,0.f,0.f,false,false},
            {TEXT("RifleReload"),TEXT("/Game/Characters/Mannequins/Anims/Firearms/GH_Rifle_Reload"),-1.f,0.f,0.f,false,false},
            {TEXT("PistolReady"),TEXT("/Game/Characters/Mannequins/Anims/Firearms/GH_Pistol_Ready"),-1.f,0.f,0.f,false,true},
            {TEXT("PistolAim"),TEXT("/Game/Characters/Mannequins/Anims/Firearms/GH_Pistol_Aim"),-1.f,0.f,0.f,false,true},
            {TEXT("PistolFire"),TEXT("/Game/Characters/Mannequins/Anims/Firearms/GH_Pistol_Fire"),-1.f,0.f,0.f,false,false},
            {TEXT("PistolReload"),TEXT("/Game/Characters/Mannequins/Anims/Firearms/GH_Pistol_Reload"),-1.f,0.f,0.f,false,false},
            {TEXT("LongPistolReady"),TEXT("/Game/Characters/Mannequins/Anims/Firearms/GH_LongPistol_Ready"),-1.f,0.f,0.f,false,true},
            {TEXT("LongPistolAim"),TEXT("/Game/Characters/Mannequins/Anims/Firearms/GH_LongPistol_Aim"),-1.f,0.f,0.f,false,true},
            {TEXT("LongPistolFire"),TEXT("/Game/Characters/Mannequins/Anims/Firearms/GH_LongPistol_Fire"),-1.f,0.f,0.f,false,false},
            {TEXT("LongPistolReload"),TEXT("/Game/Characters/Mannequins/Anims/Firearms/GH_LongPistol_Reload"),-1.f,0.f,0.f,false,false},
            {TEXT("SwordRegular"),TEXT("/Game/BrowserDownloads/DL_Quaternius_Sword_Regular_Combo"),-1.f,0.f,0.f,true,false},
            {TEXT("SwordHeavy"),TEXT("/Game/BrowserDownloads/DL_Quaternius_Sword_Heavy_Combo"),-1.f,0.f,0.f,true,false},
        };
        for (const FEntry& Entry : Entries)
        {
            if (!FPackageName::DoesPackageExist(Entry.Package)) continue;
            auto* Sequence = LoadObject<UAnimSequence>(nullptr,Entry.Package);
            if (!Sequence || Sequence->GetAdditiveAnimType() != AAT_None || Sequence->GetPlayLength() <= 0.) continue;
            Clips.Add(FName(Entry.Name),FClip{TStrongObjectPtr<UAnimSequence>(Sequence),Entry.Peak,
                Entry.In,Entry.Out,Entry.bAllowLegs,Entry.bLoop,nullptr});
        }
    }

    float FAnimLibrary::Length(FName Clip) const
    {
        const auto* Data = Clips.Find(Clip);
        return Data ? float(Data->Sequence->GetPlayLength()) : 0.f;
    }

    float FAnimLibrary::BlendIn(FName Clip) const
    {
        const auto* Data = Clips.Find(Clip);
        return Data ? Data->In : 0.f;
    }

    float FAnimLibrary::BlendOut(FName Clip) const
    {
        const auto* Data = Clips.Find(Clip);
        return Data ? Data->Out : 0.f;
    }

    float FAnimLibrary::Contact(FName Clip) const
    {
        const auto* Data = Clips.Find(Clip);
        return Data ? Data->Peak : -1.f;
    }

    // 只解压当前插值需要的原片帧，避免首击集中解压整套动作。相同序列、网格和骨链共享缓存。
    struct FClipSamples
    {
        TWeakObjectPtr<UAnimSequence> Source;
        TWeakObjectPtr<USkeletalMesh> Mesh;
        TArray<FBoneIndexType> Indices;
        TArray<TArray<FTransform>> Keys;
        int32 Frames = 0;

        void Extract(UAnimSequence& Sequence, const FBoneContainer& Required, double Phase,
            TArray<FTransform>& Out) const
        {
            FMemMark Mark(FMemStack::Get());
            FCompactPose Local;
            Local.SetBoneContainer(&Required);
            FBlendedCurve Curve;
            Curve.InitFrom(Required);
            UE::Anim::FStackAttributeContainer Attributes;
            FAnimationPoseData Sample(Local,Curve,Attributes);
            Sequence.GetBonePose(Sample,FAnimExtractContext(Phase*Sequence.GetPlayLength()));
            Out.Append(Local.GetBones());
        }

        static TSharedPtr<FClipSamples> Find(UAnimSequence& Sequence, USkeletalMesh& Asset,
            const FBoneContainer& Required)
        {
            check(IsInGameThread());
#if WITH_EDITOR
            // 初次加载时后台压缩可能尚未结束。不能把临时的原始骨骼数据当成游戏序列共享。
            if (!Sequence.IsCompressedDataValid())
            {
                UE_LOG(LogTemp,Verbose,TEXT("等待动作压缩 %s"),*Sequence.GetName());
                return nullptr;
            }
#endif
            static TArray<TWeakPtr<FClipSamples>> Pool;
            Pool.RemoveAllSwap([](const auto& Weak) { return !Weak.IsValid(); });
            for (const auto& Weak : Pool)
            {
                const auto Existing = Weak.Pin();
                if (Existing->Source.Get() == &Sequence && Existing->Mesh.Get() == &Asset &&
                    Existing->Indices == Required.GetBoneIndicesArray()) return Existing;
            }
            const int32 Count = Sequence.GetNumberOfSampledKeys();
            if (Count < 1 || Required.GetCompactPoseNumBones() <= 0 ||
                Count > MAX_int32 / Required.GetCompactPoseNumBones()) return nullptr;
            auto Data = MakeShared<FClipSamples>();
            Data->Source = &Sequence;
            Data->Mesh = &Asset;
            Data->Indices = Required.GetBoneIndicesArray();
            Data->Frames = Count - 1;
            Data->Keys.SetNum(Count);
            Pool.Add(Data);
            return Data;
        }

        const TArray<FTransform>& Key(int32 Index, const FBoneContainer& Required)
        {
            check(IsInGameThread());
            auto& Bones = Keys[Index];
            if (Bones.IsEmpty()) Extract(*Source.Get(),Required,double(Index)/FMath::Max(1,Frames),Bones);
            return Bones;
        }

        struct FPair
        {
            const TArray<FTransform>& A;
            const TArray<FTransform>& B;
            double Alpha;

            FTransform Read(int32 Bone) const
            {
                FTransform Result;
                Result.Blend(A[Bone],B[Bone],Alpha);
                return Result;
            }
        };

        FPair Sample(double Frame, const FBoneContainer& Required)
        {
            const int32 A = FMath::FloorToInt(Frame);
            const int32 B = FMath::CeilToInt(Frame);
            return {Key(A,Required),Key(B,Required),Frame-A};
        }
    };

    // 穿戴时只加载序列。完成骨骼求值后再按实际网格及 LOD 建立共享表。
    void FAnimLibrary::Prepare(USkeletalMeshComponent& Mesh)
    {
        auto* Asset = Mesh.GetSkeletalMeshAsset();
        auto* Anim = Mesh.GetAnimInstance();
        if (!Asset || !Anim) return;
        const auto& Required = Anim->GetRequiredBones();
        if (!Required.IsValid()) return;
        const auto& Bones = Asset->GetRefSkeleton();
        CachedMesh = Asset;
        Serial = Required.GetSerialNumber();
        Spine = Mesh.GetBoneIndex(TEXT("spine_01"));
        Upper.Init(0,Bones.GetNum());
        if (Spine <= 0 || !Required.Contains(Spine))
        {
            Spine = INDEX_NONE;
            return;
        }
        Upper[Spine] = 1;
        for (int32 I = Spine+1; I < Bones.GetNum(); ++I)
            Upper[I] = Upper[Bones.GetParentIndex(I)];
        for (auto& Pair : Clips)
        {
            auto& Clip = Pair.Value;
            Clip.Samples = Clip.Sequence->GetSkeleton() == Asset->GetSkeleton() ?
                FClipSamples::Find(*Clip.Sequence,*Asset,Required) : nullptr;
        }
    }

#if WITH_DEV_AUTOMATION_TESTS
    bool FAnimLibrary::CheckSamples(USkeletalMeshComponent& Mesh)
    {
        Prepare(Mesh);
        FAnimLibrary Peer;
        Peer.Prepare(Mesh);
        int32 Checked = 0;
        int64 Bytes = 0;
        double Position = 0, Degrees = 0;
        for (const auto& Pair : Clips)
        {
            const auto& Clip = Pair.Value;
            const auto* Other = Peer.Clips.Find(Pair.Key);
            if (!Clip.Samples || !Other || Other->Samples != Clip.Samples) return false;
            auto& Samples = *Clip.Samples;
            const auto& Required = Mesh.GetAnimInstance()->GetRequiredBones();
            TArray<FTransform> Direct;
            for (const double Phase : {0.,.125,.37,.6,.875,1.})
            {
                Direct.Reset();
                Samples.Extract(*Clip.Sequence,Required,Phase,Direct);
                const auto PairKeys = Samples.Sample(Phase*Samples.Frames,Required);
                for (int32 I = 0; I < Direct.Num(); ++I)
                {
                    const auto Bone = PairKeys.Read(I);
                    const double Delta = FVector::Dist(Direct[I].GetLocation(),Bone.GetLocation());
                    const double Angle = FMath::RadiansToDegrees(Direct[I].GetRotation().AngularDistance(Bone.GetRotation()));
                    if ((Delta > .05 && Delta > Position) || (Angle > .2 && Angle > Degrees))
                        UE_LOG(LogTemp,Warning,TEXT("PoseMismatch %s phase=%.3f keys=%d bone=%s cm=%.6f degrees=%.6f"),
                            *Pair.Key.ToString(),Phase,Samples.Frames,*Mesh.GetBoneName(Samples.Indices[I]).ToString(),Delta,Angle);
                    Position = FMath::Max(Position,Delta);
                    Degrees = FMath::Max(Degrees,Angle);
                    ++Checked;
                }
            }
            Bytes += Samples.Keys.GetAllocatedSize();
            for (const auto& Bones : Samples.Keys) Bytes += Bones.GetAllocatedSize();
        }
        UE_LOG(LogTemp,Display,TEXT("PoseSamples clips=%d bones=%d bytes=%lld max_cm=%.6f max_deg=%.6f"),
            Clips.Num(),Checked,Bytes,Position,Degrees);
        return Position <= .05 && Degrees <= .2;
    }
#endif

    void FAnimLibrary::BlendForwardGait(USkeletalMeshComponent& Mesh, TArray<FTransform>& Pose,
        double Stride, double Run, double Weight)
    {
        // 先混走步再混跑步，给原有的待机或侧移保留 1-Weight 的权重。
        const double Jog = Run*Weight;
        if (Run < 1. && !Blend(Mesh,Pose,TEXT("WalkForward"),float(Stride/2.),
            float((Weight-Jog)/(1.-Jog)),1.f,FQuat::Identity,EClipMode::FullBody)) return;
        if (Jog > 0. && !Blend(Mesh,Pose,TEXT("JogForward"),float(Stride/3.),
            float(Jog),1.f,FQuat::Identity,EClipMode::FullBody)) return;

        // 原片跑姿较低，绕腰部适当收直并保留摆肩，不改变脚下的接触点。
        const int32 Head = Mesh.GetBoneIndex(TEXT("head"));
        if (Head <= 0) return;
        const int32 Hip = Mesh.GetSkeletalMeshAsset()->GetRefSkeleton().GetParentIndex(Spine);
        const FVector Axis = Pose[Head].GetLocation()-Pose[Hip].GetLocation();
        const FVector Pivot = Pose[Spine].GetLocation();
        const double Pitch = FMath::Atan2(Axis.Y,Axis.Z)-FMath::DegreesToRadians(5.+6.*Run);
        const FQuat Tilt = FQuat(FVector::ForwardVector,.85*Pitch*Weight) *
            FQuat(FVector::RightVector,-.65*Weight*FMath::Atan2(Axis.X,Axis.Z));
        for (int32 I = Spine; I < Pose.Num(); ++I)
        {
            if (!Upper[I]) continue;
            Pose[I].SetLocation(Pivot + Tilt.RotateVector(Pose[I].GetLocation()-Pivot));
            Pose[I].SetRotation(Tilt * Pose[I].GetRotation());
        }
    }

    bool FAnimLibrary::Blend(USkeletalMeshComponent& Mesh, TArray<FTransform>& Pose, FName Clip,
        float Phase, float Weight, float Legs, const FQuat& Aim, EClipMode Mode)
    {
        auto* Data = Clips.Find(Clip);
        auto* Asset = Mesh.GetSkeletalMeshAsset();
        auto* Anim = Mesh.GetAnimInstance();
        if (!Data || !Asset || !Anim || Data->Sequence->GetSkeleton() != Asset->GetSkeleton()) return false;
        const auto& Bones = Asset->GetRefSkeleton();
        const auto& Required = Anim->GetRequiredBones();
        if (Pose.Num() != Bones.GetNum() || !Required.IsValid()) return false;
        if (CachedMesh.Get() != Asset || Serial != Required.GetSerialNumber() || Upper.Num() != Pose.Num())
            Prepare(Mesh);
        else if (!Data->Samples)
            Data->Samples = FClipSamples::Find(*Data->Sequence,*Asset,Required);
        if (Spine == INDEX_NONE || !Data->Samples || !FMath::IsFinite(Phase)) return false;
        if (Weight <= 0.f) return true;
        auto& Samples = *Data->Samples;
        const float Time = Data->bLoop ? Phase-FMath::FloorToFloat(Phase) : FMath::Clamp(Phase,0.f,1.f);
        const auto PairKeys = Samples.Sample(double(Time)*Samples.Frames,Required);
        const auto* Rest = Mode == EClipMode::Reaction ? &Samples.Key(0,Required) : nullptr;
        // 先保留原始组件空间，再沿骨链在局部空间混合。根骨骼不参与。
        Base.Reset(Pose.Num());
        Base.Append(Pose);
        Weight = FMath::Min(Weight,1.f);
        Legs = Data->bAllowLegs ? FMath::Clamp(Legs,0.f,1.f) : 0.f;
        const int32 Pelvis = Bones.GetParentIndex(Spine);
        FQuat WeaponHip = FQuat::Identity;
        for (int32 Index = 0; Index < Samples.Indices.Num(); ++Index)
        {
            const int32 I = Samples.Indices[Index];
            if (I <= 0) continue;
            if (Mode == EClipMode::Weapon && I == Pelvis)
                WeaponHip = Pose[0].GetRotation() * PairKeys.Read(Index).GetRotation();
            // 全身动作的骨盆、腿和上身始终同相位、同权重，不使用原片的分层设置。
            const float Alpha = (Mode == EClipMode::FullBody || Upper[I]) ? Weight : Weight * Legs;
            if (Alpha <= 0.f) continue;
            const int32 Parent = Bones.GetParentIndex(I);
            FTransform Mixed;
            const auto Local = Base[I].GetRelativeTransform(Base[Parent]);
            auto Target = PairKeys.Read(Index);
            if (Mode == EClipMode::Weapon && I == Spine)
            {
                // 移动时腿部归步态控制，把原片骨盆转向补到腰部，保留原片的持械方向。
                const FQuat Turn = Pose[Parent].GetRotation().Inverse() * WeaponHip;
                Target.SetRotation((Turn * Target.GetRotation()).GetNormalized());
            }
            else if (Rest)
            {
                // 受击只叠加相对于原片起始姿势的旋转，保留当前步态、持械和骨长。
                const FQuat Delta = Target.GetRotation() * (*Rest)[Index].GetRotation().Inverse();
                Target = Local;
                Target.SetRotation((Delta * Local.GetRotation()).GetNormalized());
            }
            Mixed.Blend(Local,Target,Alpha);
            Pose[I] = Mixed * Pose[Parent];
            if (I == Spine) Pose[I].SetRotation((Aim * Pose[I].GetRotation()).GetNormalized());
        }
        return true;
    }
}
