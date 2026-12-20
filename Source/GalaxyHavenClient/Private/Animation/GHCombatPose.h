#pragma once

#include "Animation/GHPoseTypes.h"
#include "Combat/GHImpactRouter.h"

struct FBoneContainer;
struct FReferenceSkeleton;
class USkeletalMesh;
class USkeletalMeshComponent;

namespace GH::Animation
{
    class FAnimLibrary;

    // 随网格持有。所有时间来自同一份可见动作，姿态不产生结算或通知。
    struct FCombatPose
    {
        static FQuat Facing(const USkeletalMeshComponent& Mesh, const FGHActionFrame& Frame, float Phase);
        void Apply(USkeletalMeshComponent& Mesh, TArray<FTransform>& Pose, const FPoseInput& Input,
            const FPosePlan& Plan, FAnimLibrary& Library, FPoseTrace& Trace);

    private:
        friend class FGHCombatPoseTest;
        struct FSample
        {
            EGHMotion Motion = EGHMotion::Idle;
            FName Clip;
            uint8 Step = 0;
            float Phase = 0, Weight = 0, Out = 1, Reach = 0, Coil = 0, Guard = 0, Reaction = 0;
            float Breath = 0;
            bool bLeft = false, bThird = false;
        };
        FSample Sample(const FPoseInput& Input, const FPosePlan& Plan, const UWorld* World, FGHImpactPose Impact = {});
        static float ClipTime(float Phase, float Peak, float Contact);

        int32 Life = INDEX_NONE;
        int64 StopSequence = 0;
        float Freeze = 0, Release = 0;
        EGHMotion LastMotion = EGHMotion::Idle;
        int32 Origin = 0, Duration = 0;
        uint8 Combo = 0;
        int64 Start = 0;
        float BlendMs = 0, Peak = 0, GuardMs = 0, CorrectionMs = 0;
        float Age = 0, PreviousTime = 0, Offset = 0, CorrectLeft = 0, CorrectDuration = 0;
        float WindFraction = 0, BlendStart = 0;
        float ReturnLeft = 0.f;
        double StepPhase = 0.;
        FVector Stride = FVector::ZeroVector;
        bool bFromLast = false, bNewAction = false, bNewBlend = false, bPreparing = false;

        enum class EJoint : uint8 { Other, Spine, Neck, UpperL, UpperR, LowerL, LowerR };
        struct FBone
        {
            int32 Index, Parent;
            EJoint Joint;
            FTransform Last = FTransform::Identity, From = FTransform::Identity;
        };
        TWeakObjectPtr<USkeletalMesh> Skeleton;
        uint16 BonesSerial = 0;
        bool bFullBody = false;
        TArray<FBone,TInlineAllocator<192>> Links;
        void Cache(USkeletalMesh& Asset, const FBoneContainer& Required, bool bWithLegs);
        void ApplyStance(const FReferenceSkeleton& Bones, TArray<FTransform>& Local, float Weight,
            const FSample& S, bool bSwordStance) const;
        static void Rotate(FTransform& Transform, EJoint Joint, const FSample& S);
    };
}
