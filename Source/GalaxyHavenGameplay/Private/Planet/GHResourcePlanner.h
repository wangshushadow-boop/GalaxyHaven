#pragma once

#include "Planet/GHResourceRoutes.h"

namespace GH::Planet
{
    class FHomeClimate;
    class FHomeTerrain;
    struct FHomeLayout;

    // 规划和专服复核共用第一棵树的搜索距离。
    inline constexpr double NearTreeM = 4.;

    // 天然树木排定后再选路。没有可达林带时淘汰整张候选图。
    TArray<FResourceRoute> PlanResourceRoutes(const FHomeTerrain& Field, const FHomeClimate& Climate,
        const FHomeLayout& Layout);
}
