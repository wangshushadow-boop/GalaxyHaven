#pragma once

#include "CoreMinimal.h"

class USkeletalMeshComponent;
class UStaticMeshComponent;

namespace GH::Animation
{
    struct FPoseTrace;
    struct FAirJumpPose
    {
        void Prepare(AActor& Owner);
        void Apply(USkeletalMeshComponent& Body, TArray<FTransform>& Pose, float Age, bool bSwing, FPoseTrace& Trace);

    private:
        TWeakObjectPtr<UStaticMeshComponent> Ring;
    };
}
