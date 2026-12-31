#pragma once

namespace GH::Transit
{
    inline constexpr float TransferSeconds = 60.f;

    // 专服单调时钟。验票不能延长航班，提交后只给首批分页和首次现场确认续时。
    struct FLandingDeadline
    {
        double Until = 0.;
        unsigned Page = 0;
        bool bCommitted = false;
        bool bConfirmed = false;

        constexpr void Commit(double Now)
        {
            bCommitted = true;
            Until = Now + TransferSeconds;
        }

        constexpr bool TimedOut(double Now, unsigned InitialPage, bool bSceneReady)
        {
            if (Now >= Until) return true;
            if (bCommitted && !bConfirmed && (InitialPage > Page || bSceneReady))
            {
                Page = InitialPage;
                bConfirmed = bSceneReady;
                Until = Now + TransferSeconds;
            }
            return false;
        }
    };
}
