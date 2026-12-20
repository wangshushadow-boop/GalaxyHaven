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

    // UE 编辑器的 GetBonePose 每次解压都会创建读锁。按原片帧率预采样，角色仅共享
    // 同一序列、网格和必需骨链的局部变换。最后一个角色释放引用后缓存自行失效。
    struct FClipSamples
    {
        TWeakObjectPtr<UAnimSequence> Source;
        TWeakObjectPtr<USkeletalMesh> Mesh;
        TArray<FBoneIndexType> Indices;
        TArray<FTransform> Keys;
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

        static TSharedPtr<const FClipSamples> Find(UAnimSequence& Sequence, USkeletalMesh& Asset,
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
            static TArray<TWeakPtr<const FClipSamples>> Pool;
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
            Data->Keys.Reserve(Count * Data->Indices.Num());
            for (int32 I = 0; I < Count; ++I)
                Data->Extract(Sequence,Required,double(I)/FMath::Max(1,Count-1),Data->Keys);
            Pool.Add(Data);
            return Data;
        }

        FTransform Read(int32 Bone, double Frame) const
        {
            const int32 A = FMath::FloorToInt(Frame);
            const int32 B = FMath::Min(A+1,Frames);
            FTransform Result;
            Result.Blend(Keys[A*Indices.Num()+Bone],Keys[B*Indices.Num()+Bone],Frame-A);
            return Result;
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
            const auto& Samples = *Clip.Samples;
            Bytes += Samples.Keys.GetAllocatedSize();
            TArray<FTransform> Direct;
            for (const double Phase : {0.,.125,.37,.6,.875,1.})
            {
                Direct.Reset();
                Samples.Extract(*Clip.Sequence,Mesh.GetAnimInstance()->GetRequiredBones(),Phase,Direct);
                for (int32 I = 0; I < Direct.Num(); ++I)
                {
                    const auto Bone = Samples.Read(I,Phase*Samples.Frames);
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
        }
        UE_LOG(LogTemp,Display,TEXT("PoseSamples clips=%d bones=%d bytes=%lld max_cm=%.6f max_deg=%.6f"),
            Clips.Num(),Checked,Bytes,Position,Degrees);
        return Position <= .05 && Degrees <= .2;
    }
#endif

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
        const auto& Samples = *Data->Samples;
        const float Time = Data->bLoop ? Phase-FMath::FloorToFloat(Phase) : FMath::Clamp(Phase,0.f,1.f);
        const double Frame = double(Time)*Samples.Frames;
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
                WeaponHip = Pose[0].GetRotation() * Samples.Read(Index,Frame).GetRotation();
            const float Alpha = Upper[I] ? Weight : Weight * Legs;
            if (Alpha <= 0.f) continue;
            const int32 Parent = Bones.GetParentIndex(I);
            FTransform Mixed;
            const auto Local = Base[I].GetRelativeTransform(Base[Parent]);
            auto Target = Samples.Read(Index,Frame);
            if (Mode == EClipMode::Weapon && I == Spine)
            {
                // 移动时腿部归步态控制，把原片骨盆转向补到腰部，保留原片的持械方向。
                const FQuat Turn = Pose[Parent].GetRotation().Inverse() * WeaponHip;
                Target.SetRotation((Turn * Target.GetRotation()).GetNormalized());
            }
            else if (Mode == EClipMode::Reaction)
            {
                // 受击只叠加相对于原片起始姿势的旋转，保留当前步态、持械和骨长。
                const FQuat Delta = Target.GetRotation() * Samples.Keys[Index].GetRotation().Inverse();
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
