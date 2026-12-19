#include "Animation/GHPoseTypes.h"

namespace GH::Animation
{
    FOnPose& OnPose()
    {
        static FOnPose Event;
        return Event;
    }

    FPosePlan Resolve(const FPoseInput& Input)
    {
        FPosePlan Plan;
        Plan.Base = Input.Base;
        if (Input.Base != EBase::Travel) return Plan;
        const auto& Action = Input.Action;
        switch (Action.Frame.Motion)
        {
        case EGHMotion::Idle:
            if (Action.HeldMs < 0) break;
            [[fallthrough]];
        case EGHMotion::Strike:
        case EGHMotion::Charge:
        case EGHMotion::Heavy:
        case EGHMotion::Dash:
        case EGHMotion::Guard:
        case EGHMotion::MultiHit:
            Plan.Upper = EUpper::Combat;
            return Plan;
        default: break;
        }
        if (Input.bUsing) Plan.Upper = EUpper::Tool;
        else if (Input.Gesture != EGHWorkGesture::None) Plan.Upper = EUpper::Gesture;
        else if (Input.bCarrying) Plan.Upper = EUpper::Carry;
        Plan.bEquipment = Plan.Upper == EUpper::Tool || Plan.Upper == EUpper::Free;
        return Plan;
    }
}
