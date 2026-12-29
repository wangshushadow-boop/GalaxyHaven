#pragma once

#include "Action/GHActions.h"
#include "Planet/GHEquipment.h"

namespace GH::Animation
{
    enum class EBase : uint8 { Travel, Roll, Slide, Mounted, Down, Climb };
    enum class EUpper : uint8 { Free, Combat, Tool, Gesture, Carry };

    struct FPoseInput
    {
        FGHActionView Action;
        FGHCounterReport Counter;
        EBase Base = EBase::Travel;
        EGHHeldItem Item = EGHHeldItem::Empty;
        EGHWorkGesture Gesture = EGHWorkGesture::None;
        int32 GestureId = 0;
        float GestureAge = 0;
        float GestureDuration = 0;
        float TravelPhase = 0;
        float ToolPhase = 0;
        FVector Target = FVector::ZeroVector;
        bool bUsing = false;
        bool bCarrying = false;
        float Speed = 0;
        bool bLegs = false;
        float Delta = 0;
        int32 Health = 0;
    };

    struct FPosePlan
    {
        EBase Base = EBase::Travel;
        EUpper Upper = EUpper::Free;
        bool bEquipment = false;
    };

    struct FPoseTrace
    {
        FPosePlan Plan;
        FName Clip;
        FName Reason;
        FName ReactionClip;
        float ReactionPhase = 0, ReactionWeight = 0;
        bool bSwordSequence = false;
        float Weight = 0;
        float Phase = 0;
        float CorrectionMs = 0;
        float StrikeBlendMs = 0, StrikePeak = 0, GuardRaiseMs = 0;
        float HandErrorCm = -1;
        float IKWeight = 0;
    };

    // 仅订阅监控和自动化接收本帧数据，不存储历史或跨进程发送。
    DECLARE_MULTICAST_DELEGATE_ThreeParams(FOnPose, const AActor&, const FPoseInput&, const FPoseTrace&);
    FOnPose& OnPose();

    FPosePlan Resolve(const FPoseInput& Input);
}
