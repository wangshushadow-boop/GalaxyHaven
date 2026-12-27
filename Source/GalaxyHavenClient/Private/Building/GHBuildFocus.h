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
        };

        const TOptional<FTarget>& Target() const { return Current; }
        bool Pinned() const { return Pin != EPin::None; }
        bool Locked() const { return Pin == EPin::Manual; }
        bool FollowsCamera() const { return Pin == EPin::Camera; }
        void Reset() { Pin = EPin::None; Current.Reset(); }
        void ClearUnpinned() { if (!Pinned()) Current.Reset(); }
        void Unlock() { Pin = EPin::None; }
        void Lock() { if (Current) Pin = EPin::Manual; }
        void PinCamera(const FGHBuildRequest* End = nullptr);
        void Track(FVector Eye, FVector Aim, const FGHBuildRequest& Hit);
        void Update(const FGHBuildRequest& Request, EPlacement& Result);

    private:
        enum class EPin : uint8 { None, Camera, Manual };
        EPin Pin = EPin::None;
        TOptional<FTarget> Current;
    };
}
