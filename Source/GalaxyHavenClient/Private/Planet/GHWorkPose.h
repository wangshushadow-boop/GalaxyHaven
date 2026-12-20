#pragma once

#include "Animation/GHPoseTypes.h"

class USkeletalMeshComponent;
namespace GH::Animation { class FAnimLibrary; }

namespace GH::Planet
{
    // 手势和持续持物可以交叉过渡。工具与翻滚各自有独立的程序替代。
    struct FWorkPose
    {
        void Apply(USkeletalMeshComponent& Mesh, TArray<FTransform>& Pose, const Animation::FPoseInput& Input,
            const Animation::FPosePlan& Plan, Animation::FAnimLibrary& Library, Animation::FPoseTrace& Trace);
    private:
        static bool BackRoll(USkeletalMeshComponent& Mesh, TArray<FTransform>& Pose, float Phase,
            Animation::FPoseTrace& Trace);
        int32 Life = 0, GestureId = 0, Suppressed = 0;
        float CarryWeight = 0, LastToolPhase = -1;
        float BlendIn = 0, MineOut = 0, Rate = 1;
    };
}
