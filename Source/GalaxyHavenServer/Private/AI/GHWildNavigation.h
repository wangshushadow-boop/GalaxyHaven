#pragma once

#include "AI/GHSurfacePath.h"
#include "Misc/TVariant.h"

namespace GH::AI
{
    struct FDirect { int32 StalledSteps = 0; };
    struct FQueued { double Since; };
    struct FBackoff { double RetryAt; };
    struct FWaitingArea { FBox Bounds; };
    struct FFollowing
    {
        TArray<FVector> PointsCm;
        int32 Next = 0;
    };

    // 查询与拒绝只记录在当前模拟步，不让上一条日志参与状态转换。
    struct FNavEvent
    {
        FPathStamp Stamp;
        TOptional<EPathStatus> QueryStatus;
        EPathReject Reject = EPathReject::None;
    };

    struct FNavTask
    {
        static constexpr int32 StallLimit = 3;
        FPathStamp Stamp;
        FSurfaceGoal Anchor;
        FVector HomeCm = FVector::ZeroVector;
        double LeashCm = 0.;
        TVariant<FDirect, FQueued, FBackoff, FFollowing, FWaitingArea> State{};

        // 同一任务允许目标移动。只有复用已生成的路线时才检查坐标偏移。
        bool MatchesGoal(const FSurfaceGoal& Goal, const FVector& Home, double Leash) const
        {
            return Anchor.Type == Goal.Type && Anchor.BiteRangeCm == Goal.BiteRangeCm &&
                HomeCm == Home && LeashCm == Leash;
        }

        bool CanTakeSmallStep() const
        {
            const auto* Direct = State.TryGet<FDirect>();
            return Direct && Direct->StalledSteps < StallLimit;
        }

        void Direct(int32 StalledSteps = 0)
        {
            Stamp.RequestId = 0;
            State.Set<FDirect>({StalledSteps});
        }

        void Queue(double Now)
        {
            Stamp.RequestId = 0;
            if (!State.IsType<FQueued>()) State.Set<FQueued>({Now});
        }

        void Backoff(double Now)
        {
            State.Set<FBackoff>({Now + 1.5});
        }
    };

    struct FWildNavigation
    {
        uint64 LastRequestId = 0;
        TOptional<FNavTask> Task;

        const FQueued* Waiting() const { return Task ? Task->State.TryGet<FQueued>() : nullptr; }
        void Reset() { Task.Reset(); }
    };
}
