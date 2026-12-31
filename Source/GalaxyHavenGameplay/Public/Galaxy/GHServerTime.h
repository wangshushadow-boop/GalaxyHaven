#pragma once

#include "CoreMinimal.h"

namespace GH::Time
{
    struct FBootClock
    {
        FGuid Boot;
        int64 Millis = -1;
    };

    DECLARE_DELEGATE_RetVal(FBootClock, FClock);
    extern GALAXYHAVENGAMEPLAY_API FClock Clock;
    DECLARE_DELEGATE_RetVal(int64, FCalendar);
    extern GALAXYHAVENGAMEPLAY_API FCalendar Calendar;

    // 正式专服的租约、农场与市场共享同一时间轴。无存档的测试世界使用本机时间。
    inline int64 Now()
    {
        return Calendar.IsBound() ? Calendar.Execute() : FDateTime::UtcNow().ToUnixTimestamp();
    }
}
