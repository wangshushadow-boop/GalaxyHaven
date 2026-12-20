#pragma once
#include "Animation/GHPoseTypes.h"

class USkeletalMesh;
class USkeletalMeshComponent;

namespace GH::Planet
{
    struct FToolPose
    {
        void PrepareSword(USkeletalMeshComponent& Mesh, TArray<FTransform>& Pose,
            const Animation::FPoseInput& Input, const Animation::FPosePlan& Plan);
        void Apply(USkeletalMeshComponent& Mesh, TArray<FTransform>& Pose,
            const Animation::FPoseInput& Input, Animation::FPoseTrace& Trace);
        void TraceBlade(USkeletalMeshComponent& Mesh, const TArray<FTransform>& Pose,
            const Animation::FPoseInput& Input, const Animation::FPoseTrace& Trace) const;
    private:
        TWeakObjectPtr<USkeletalMesh> Cached;
        int32 Spine, Chest, Neck, UpperR, LowerR, HandR, UpperL, LowerL, HandL;
        int32 Tips[4]{};
        bool bReady = false;
        float IK = -1, SwordPeak = 0;
        int32 LastSwing = -1, LastCombo = -1;
        int32 SwordLife = INDEX_NONE;
        double Stride = 0.;
        int32 LeftTips[4]{};
        TOptional<FVector2D> AimAngles;
        void Weapon(USkeletalMeshComponent& Mesh, TArray<FTransform>& Pose,
            const Animation::FPoseInput& Input, Animation::FPoseTrace& Trace);
    };
}
