#pragma once

#include "Building/GHBuildRequest.h"

namespace GH::Building
{
    // 组合和单件共用同一条瞄准射线。锁定只固定目标，报价每次重算。
    class FBuildFocus
    {
    public:
        struct FTarget
        {
            FVector Eye, Aim, Point;
            int32 TargetId;
            int32 SnapEnd;
        };

        const TOptional<FTarget>& Target() const { return Current; }
        int32 SnapEnd() const { return Current ? Current->SnapEnd : 0; }
        bool Pinned() const { return bPinned; }
        void Reset() { Unlock(); Current.Reset(); }
        void ClearUnpinned() { if (!Pinned()) Current.Reset(); }
        void Unlock() { bPinned = false; }
        void PinTarget() { bPinned = Current.IsSet(); }
        void Stabilize(FVector Eye, FVector& Aim) const;
        void Track(const FTarget& Next);
        void Update(const FGHBuildRequest& Request, EPlacement& Result);

    private:
        bool bPinned = false;
        TOptional<FTarget> Current;
    };
}
