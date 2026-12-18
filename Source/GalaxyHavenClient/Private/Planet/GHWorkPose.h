#pragma once

#include "CoreMinimal.h"
#include "UObject/StrongObjectPtr.h"

class UAnimSequence;
class USkeletalMeshComponent;

namespace GH::Planet
{
    // 每个角色维护自己的搬运过渡，动画资源由 UE 共享。
    struct FWorkPose
    {
        FWorkPose();
        bool Apply(USkeletalMeshComponent& Mesh, TArray<FTransform>& Pose);

    private:
        TStrongObjectPtr<UAnimSequence> Mine, Pickup, Carry, Place, Roll;
        float CarryWeight = 0;
    };
}
