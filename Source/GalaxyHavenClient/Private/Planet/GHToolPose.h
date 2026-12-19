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
        float IK = -1;
        int32 LeftTips[4]{};
        float LastShot = -1;
        FVector Launch = FVector::ZeroVector;
        void Weapon(USkeletalMeshComponent& Mesh, TArray<FTransform>& Pose,
            const Animation::FPoseInput& Input, Animation::FPoseTrace& Trace);
    };
}
