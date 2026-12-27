#pragma once

#include "CoreMinimal.h"

namespace GH::Planet
{
    // 温度用摄氏度，其余为 0～1 的权重。岸带仅指河湖床之外受水系影响的陆地。
    struct FEnvironment
    {
        double TemperatureC = 0;
        double Moisture = 0;
        double River = 0;
        double Lake = 0;
        double Bank = 0;
    };

    // 根部为相对星心的米制坐标。编号来自全星球候选，不能用区块或实例下标替代。
    struct FTree
    {
        int32 Id = INDEX_NONE;
        FVector RootM = FVector::ZeroVector;
        double HeightM = 0;
        double RadiusM = 0;
    };

    // 全部模板共用的同步上限，单个模板可以使用更小的树木预算。
    inline constexpr int32 MaxHomeTrees = 2048;
}
