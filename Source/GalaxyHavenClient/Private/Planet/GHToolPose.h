#pragma once
#include "Animation/GHPoseTypes.h"

class USkeletalMesh;
class USkeletalMeshComponent;

namespace GH::Planet
{
    struct FToolPose
    {
        void Apply(USkeletalMeshComponent& Mesh, TArray<FTransform>& Pose,
            const Animation::FPoseInput& Input, Animation::FPoseTrace& Trace);
    private:
        TWeakObjectPtr<USkeletalMesh> Cached;
        int32 Spine, Chest, Neck, UpperR, LowerR, HandR, UpperL, LowerL, HandL;
        int32 Tips[4]{};
        bool bReady = false;
        float IK = -1, SwordPeak = 0;
        int32 LastSwing = -1, LastCombo = -1;
        int32 LeftTips[4]{};
        FVector SmoothedAim = FVector::ZeroVector;
        void Weapon(USkeletalMeshComponent& Mesh, TArray<FTransform>& Pose,
            const Animation::FPoseInput& Input, Animation::FPoseTrace& Trace);
    };
}
