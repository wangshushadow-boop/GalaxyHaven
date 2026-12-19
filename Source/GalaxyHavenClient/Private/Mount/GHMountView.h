#pragma once

#include "CoreMinimal.h"

class USkeletalMeshComponent;

namespace GH::Mount
{
    void Startup();
    void Shutdown();
    bool ApplyPose(USkeletalMeshComponent& Body, TArray<FTransform>& Pose);
}
