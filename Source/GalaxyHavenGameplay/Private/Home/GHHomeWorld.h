#pragma once

#include "CoreMinimal.h"

struct FGHPlanetGeneration;

namespace GH::Home
{
    bool ReadGeneration(TConstArrayView<uint8> Data, uint32 Seed, FGHPlanetGeneration& Out);
    bool CaptureWorld(UWorld& World, TArray<uint8>& Out);
    // 只在天然星球初始化后、打开场景前调用。失败时不发布该世界。
    bool RestoreWorld(UWorld& World, TConstArrayView<uint8> Data);
}
