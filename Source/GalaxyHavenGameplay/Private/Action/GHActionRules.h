#pragma once

#include "Action/GHActions.h"
#include <gametools/action/action.hpp>
#include <gametools/action/combo.hpp>

DECLARE_LOG_CATEGORY_EXTERN(LogGHMelee, Log, All);

namespace GH::Actions
{
    UGHJourney* Journal(AGHPlanetCharacter& Pawn);
    FGHPressRules ReadPress(const AGHPlanetCharacter& Pawn);
    gametools::action::ComboPlan FollowUp(const FGHActionFrame& Frame, EGHMotion Move, int64 Time,
                                         TOptional<uint8> Weapon = {});
    gametools::action::Decision Check(const AGHPlanetCharacter& Pawn, FGHActionFrame Frame,
                                      int64 Time, EGHMotion Request, bool bBuffer,
                                      const gametools::action::ComboPlan* ReleasePlan = nullptr);

    inline bool SwordGuard(const FGHActionFrame& Frame)
    {
        return Frame.Motion == EGHMotion::Guard && Frame.bSword;
    }

    // 失焦或换装优先取消当前按压。只有松手后才以缓存编号请求取消。
    inline int32 PendingPress(const FGHActionFrame& Frame)
    {
        return Frame.PressId ? Frame.PressId : Frame.QueuedId;
    }

    inline bool IsCharging(const FGHActionFrame& Frame, int64 Time)
    {
        return Frame.PressId && Frame.Timing.Stage(Time - Frame.PressedMs) != GH::Melee::EStage::Tap;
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

// 同一次松手共用分档和接招结果。缓存执行时保留原按压时长，用最新时间重新判定接招。
struct UGHActions::FMeleeRelease
{
    const FGHActionFrame& Before;
    const FGHPressRules& Rules;
    int64 Time;
    int64 HeldMs = Time - Before.PressedMs;
    GH::Melee::EStage Tier = Before.Timing.Stage(HeldMs);
    EGHMotion Move = Tier == GH::Melee::EStage::Tap ? EGHMotion::Strike : EGHMotion::Heavy;
    gametools::action::ComboPlan Plan = GH::Actions::FollowUp(Before, Move, Time, Rules.Melee.Shape.WeaponEntry);
    FGHActionFrame Queue() const;
    bool YieldsToQueue() const
    {
        return Move == EGHMotion::Strike && Before.QueuedId && Time < Before.ExpiresMs;
    }
};
