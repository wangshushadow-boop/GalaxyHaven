#pragma once

#include "CoreMinimal.h"
#include "Planet/GHWildBeast.h"

namespace GH::AI
{
    struct FPlayerRef
    {
        TWeakObjectPtr<AGHPlanetCharacter> Pawn;
        int32 Life = 0;
        AGHPlanetCharacter* Resolve(const UWorld* World) const;
        bool operator==(const FPlayerRef&) const = default;
    };

    // 只描述本步可用的信息。失去视线后只接受激怒记忆或编组尚未过期的目击。
    struct FWildObservation
    {
        TWeakObjectPtr<AGHWildBeast> Beast;
        int32 Encounter = 0;
        EGHWildPhase Phase = EGHWildPhase::Roam;
        FPlayerRef Focus;
        TOptional<FPlayerRef> Seen;
        TOptional<FVector> PursuitPoint;
        bool bLocalTarget = false;
        bool bCanPursue = false;
        bool bVisible = false;
        bool bCanStartBite = false;
        bool bAtHome = false;
        bool bOutsidePatrol = false;
    };

    enum class EWildOp : uint8 { Walk, Acquire, Approach, Hold, Warn, Return, GoHome, ResumeRoam };
    // 记忆点和编组站位只给坐标。只有亲眼看到目标时才搜索能发起预警的站位。
    enum class EWildGoal : uint8 { Point, Home, Bite };
    enum class EWildReason : uint8 { Patrol, Sighted, Tracking, InReach, LostSight, Leash, Home, Committed, Withdraw };
    enum class EStep : uint8 { Applied, Blocked, Stale, Arrived, Pending };

    struct FWildIntent
    {
        TWeakObjectPtr<AGHWildBeast> Beast;
        int32 Encounter;
        EGHWildPhase From;
        EWildOp Op;
        EWildReason Reason;
        FPlayerRef Target;
        TOptional<FVector> Point;
        EWildGoal Goal = EWildGoal::Point;
    };

    // 决策不访问场景、不解引用角色，也不消费巡游随机数。
    FWildIntent DecideWild(const FWildObservation& In, TOptional<EGHWildChoice> Choice);
}
