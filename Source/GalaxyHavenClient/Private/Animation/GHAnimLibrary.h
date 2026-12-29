#pragma once

#include "CoreMinimal.h"
#include "UObject/StrongObjectPtr.h"

class UAnimSequence;
class USkeletalMesh;
class USkeletalMeshComponent;

namespace GH::Animation
{
    struct FClipSamples;
    enum class EClipMode : uint8 { Local, Weapon, Reaction, FullBody };

    // 每个角色在穿戴时预取可用的序列。缺片不阻止其他片段使用。
    class FAnimLibrary
    {
    public:
        FAnimLibrary();
#if WITH_DEV_AUTOMATION_TESTS
        bool CheckSamples(USkeletalMeshComponent& Mesh);
#endif
        bool Has(FName Clip) const { return Clips.Contains(Clip); }
        float Length(FName Clip) const;
        // 没有标定的接触点返回 -1，调用方保持线性采样。
        float Contact(FName Clip) const;
        float BlendIn(FName Clip) const;
        float BlendOut(FName Clip) const;
        bool Blend(USkeletalMeshComponent& Mesh, TArray<FTransform>& Pose, FName Clip,
            float Phase, float Weight, float Legs, const FQuat& Aim = FQuat::Identity,
            EClipMode Mode = EClipMode::Local);
        void Disable(FName Clip) { Clips.Remove(Clip); }
        void BlendForwardGait(USkeletalMeshComponent& Mesh, TArray<FTransform>& Pose,
            double Stride, double Run, double Weight);

    private:
        void Prepare(USkeletalMeshComponent& Mesh);
        struct FClip
        {
            TStrongObjectPtr<UAnimSequence> Sequence;
            float Peak;
            float In, Out;
            bool bAllowLegs;
            bool bLoop;
            TSharedPtr<FClipSamples> Samples;
        };
        TMap<FName,FClip> Clips;
        TWeakObjectPtr<USkeletalMesh> CachedMesh;
        int32 Spine = INDEX_NONE;
        uint16 Serial = 0;
        TArray<uint8,TInlineAllocator<192>> Upper;
        TArray<FTransform,TInlineAllocator<192>> Base;
    };
}
