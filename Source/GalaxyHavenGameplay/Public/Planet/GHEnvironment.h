#pragma once

#include "CoreMinimal.h"

namespace GH::Planet
{
    // 天然环境不受本局挖填影响。区域坡度为高差比，落脚仍以现场法线为准。
    struct FEnvironment
    {
        double TemperatureC = 0;
        double SoilDepthM = 0;
        double RegionalGrade = 0;
        // 以下均为 0～1 的权重。岸带只指河湖床以外的陆地。
        double Moisture = 0;
        double River = 0;
        double Lake = 0;
        double Bank = 0;

        bool WaterBed() const { return River > 0. || Lake > 0.; }
    };

    // A、B 为基准球上的局部米坐标，按下游方向排列。湖的两端重合，Width 为半宽或湖半径。
    struct FWaterReach
    {
        FVector A, B;
        double Width, Depth;
        bool bLake;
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
