#pragma once

#include "CoreMinimal.h"

namespace GH::Home
{
    // 修订只跟踪地表与结构。刚体运动和设施还需在定时存档及离星时采样。
    uint64 WorldVersion(const UWorld& World);
    bool CaptureWorld(UWorld& World, TArray<uint8>& Out);
    // 只在天然星球初始化后、打开场景前调用。失败时不发布该世界。
    bool RestoreWorld(UWorld& World, TConstArrayView<uint8> Data);
}
