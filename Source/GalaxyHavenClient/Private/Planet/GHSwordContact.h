#pragma once

#include "Animation/GHPoseTypes.h"

class USkeletalMesh;
class USkeletalMeshComponent;

namespace GH::Planet
{
    // 只校正客户端的最终骨架，角色胶囊和命中范围仍由移动、战斗规则决定。
    struct FSwordContact
    {
        void Apply(USkeletalMeshComponent& Mesh, TArray<FTransform>& Pose,
            const Animation::FPoseInput& Input, const Animation::FPosePlan& Plan);

    private:
        struct FFoot
        {
            int32 Thigh, Knee, Ankle;
            FVector Heel, Toe;
            double Lift = 0.;
        };
        FFoot Feet[2]{};
        TWeakObjectPtr<USkeletalMesh> Asset;
        int32 Pelvis, Chest, Spine, Head, Hand, Elbow, LeftHand, LeftElbow;
        int32 Life = INDEX_NONE;
        double HipLift = 0.;
        bool bValid = false;
        void Cache(USkeletalMesh& Mesh);
        void FitFeet(USkeletalMeshComponent& Mesh, TArray<FTransform>& Pose, float Delta);
        void ClearBlade(USkeletalMeshComponent& Mesh, TArray<FTransform>& Pose) const;
    };
}
