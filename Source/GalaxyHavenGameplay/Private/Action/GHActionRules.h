#pragma once

#include "Action/GHActions.h"
#include <gametools/action/action.hpp>

DECLARE_LOG_CATEGORY_EXTERN(LogGHMelee, Log, All);

namespace GH::Actions
{
    UGHJourney* Journal(AGHPlanetCharacter& Pawn);
    FGHPressRules ReadPress(const AGHPlanetCharacter& Pawn);
    gametools::action::Decision Check(const AGHPlanetCharacter& Pawn, FGHActionFrame Frame,
                                      int64 Time, EGHMotion Request, bool bBuffer);

    inline bool SwordGuard(const FGHActionFrame& Frame)
    {
        return Frame.Motion == EGHMotion::Guard && Frame.bSword;
    }

    // 失焦或换装优先取消当前按压。只有松手后才以缓存编号请求取消。
    inline int32 PendingPress(const FGHActionFrame& Frame)
    {
        return Frame.PressId ? Frame.PressId : Frame.QueuedId;
    }

    inline bool ChargeReplacesQueue(const FGHActionFrame& Frame, int64 Time)
    {
        return Frame.PressId && Time - Frame.PressedMs >= Frame.Timing.LightMs;
    }

    inline void DropPress(FGHActionFrame& Frame)
    {
        Frame.PressId = 0;
        Frame.PressedMs = 0;
    }

    inline void DropQueue(FGHActionFrame& Frame)
    {
        Frame.QueuedId = 0;
        Frame.ExpiresMs = 0;
    }

    inline void DropInputs(FGHActionFrame& Frame)
    {
        DropPress(Frame);
        DropQueue(Frame);
    }
}
