#pragma once

#include "Galaxy/GHServerTime.h"

class FSQLiteDatabase;

namespace GH::Time
{
    // 标识缺失时只在本进程内计时，毫秒数为 -1 表示时钟不可用。
    FBootClock ReadBootClock();

    // 在银河的独占事务内保存计时原点。自然到期不依赖截止时刻的写入成功。
    class FServerCalendar
    {
    public:
        bool Start(FSQLiteDatabase& Database, bool& bInterrupted);
        void Stop(FSQLiteDatabase& Database) const;
        int64 Now() const;
    private:
        int64 OriginMs = 0;
        mutable int64 LastMs = 0;
        int64 Sample() const;
    };
}
