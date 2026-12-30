#pragma once

#include "Inventory/GHMaterials.h"
#include "Planet/GHPlanetNoise.h"
#include <cmath>

namespace GH::Planet
{
    // 只查询天然岩石。施工覆盖、土层和任务铜矿由调用方优先判定。
    class FOreVeins
    {
    public:
        static constexpr int32 IronMinGrade = 1200;

        explicit FOreVeins(uint32 Seed)
            : Fold(MakePlanetNoise(Seed, "ore/fold", 24.)),
              Mineral(MakePlanetNoise(Seed, "ore/mineral", 12.))
        {
        }

        Inventory::EResource Material(FPointM P, double BuriedM, int32 CopperMaxGrade) const
        {
            // 沿三维噪声的零等值面成带。埋深从 2 米到 16 米时逐渐放宽，阈值按万分位取整。
            const double Deep = FMath::SmoothStep(2., 16., BuriedM);
            const double HalfBand = std::round(FMath::Lerp(800., 1300., Deep));
            if (std::round(FMath::Abs(NoiseAt(Fold, P)) * 10000.) > HalfBand) return Inventory::Stone;

            // 只在带内采样矿化程度。两端分别富铁和富铜，中间保留岩石让矿脉自然中断。
            const double Grade = std::round(NoiseAt(Mineral, P) * 10000.);
            if (Grade >= IronMinGrade) return Inventory::IronOre;
            if (Grade <= CopperMaxGrade) return Inventory::CopperOre;
            return Inventory::Stone;
        }

    private:
        FastNoiseLite Fold, Mineral;
    };
}
