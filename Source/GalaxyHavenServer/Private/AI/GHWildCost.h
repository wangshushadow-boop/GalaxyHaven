#pragma once

#include "Combat/GHCombatTarget.h"

namespace GH::AI
{
    // 每次 Advance 独占一份样本。分段先累计整群的时钟周期，输出时再统一转为微秒。
    struct FWildCostStep
    {
        uint64 Advance = 0;
        uint64 Sense = 0;
        uint64 Decision = 0;
        uint64 Path = 0;
        GH::Combat::FSightStats Sight;
        int32 Spacing = 0;
        int32 Sweeps = 0;
        int32 Requests = 0;
        int32 Pending = 0;
        int32 Stale = 0;
        int32 Budget = 0;
        int32 Expanded = 0;
        int32 Invalidated = 0;
        int32 Chasing = 0;
        int32 Blocked = 0;
        // 单列追击产生的寻路和最终受阻，排除回巢、占位及路径探测。
        int32 ChaseRequests = 0;
        int32 ChaseBlocked = 0;
    };

    // 无采样窗口时不读时钟。作用域涵盖提前退出，避免漏掉拒绝路径。
    class FWildCostTimer
    {
    public:
        FWildCostTimer(FWildCostStep* Step, uint64 FWildCostStep::* Field)
            : Total(Step ? &(Step->*Field) : nullptr), Start(Total ? FPlatformTime::Cycles64() : 0) {}

        ~FWildCostTimer()
        {
            if (Total) *Total += FPlatformTime::Cycles64() - Start;
        }

    private:
        uint64* Total;
        uint64 Start;
    };
}
