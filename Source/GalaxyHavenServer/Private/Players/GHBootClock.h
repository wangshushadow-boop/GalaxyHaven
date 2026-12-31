#pragma once

#include "Coop/GHCoopTypes.h"

namespace GH::Coop
{
    // 标识缺失时只在本进程内计时，毫秒数为 -1 表示时钟不可用。
    FBootClock ReadBootClock();
}
