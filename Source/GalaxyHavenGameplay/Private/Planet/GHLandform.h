#pragma once

#include "Planet/GHPlanetNoise.h"
#include <gametools/planet/sphere.hpp>

struct FGHPlanetTemplateRow;

namespace GH::Planet
{
    // 地貌只依赖基准球位置和模板。粗网和现场使用相同的山系，现场再补短波起伏。
    class FLandform
    {
    public:
        FLandform(uint32 Seed, double RadiusM, const FGHPlanetTemplateRow& Config);
        double Height(FVector Unit, double DetailWeight = 0.) const;
        gametools::planet::RadialRange Shell() const { return {Radius - Relief, Radius + Relief}; }

        const double Radius, Relief;

    private:
        const double RidgeHeight;
        FastNoiseLite Region, Rolling, Ridge, Detail;
    };
}
