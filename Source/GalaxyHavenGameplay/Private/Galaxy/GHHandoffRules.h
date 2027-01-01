#pragma once

#include <gametools/action/progress.hpp>

namespace GH::Transit
{
    inline constexpr float TransferSeconds = 60.f;

    struct FLandingDeadline
    {
        gametools::action::ProgressDeadline Timer;
        bool bCommitted = false;

        constexpr void Commit(double Now)
        {
            bCommitted = true;
            Timer.until = Now + TransferSeconds;
        }
        constexpr bool TimedOut(double Now) const { return Timer.expired(Now); }
        constexpr void Progress(double Now, unsigned Page, bool bReady)
        {
            if (bCommitted) Timer.advance(Now, TransferSeconds, Page, bReady);
        }
    };
}
