#include "Planet/GHLandform.h"
#include "Data/GHPlanetRows.h"

namespace GH::Planet
{
    FLandform::FLandform(uint32 Seed, double RadiusM, const FGHPlanetTemplateRow& Config)
        : Radius(RadiusM), Relief(Config.ReliefM), RidgeHeight(FMath::Min(double(Config.RidgeHeightM), .68 * Relief)),
          Region(MakePlanetNoise(Seed, "land/region", Config.RegionScaleM * 1.5)),
          Rolling(MakePlanetNoise(Seed, "land/rolling", Config.RegionScaleM)),
          Ridge(MakePlanetNoise(Seed, "land/ridge", Config.RidgeHalfWidthM * 5.)),
          Detail(MakePlanetNoise(Seed, "land/detail", 14.))
    {
        Rolling.SetFractalType(FastNoiseLite::FractalType_FBm);
        Rolling.SetFractalOctaves(2);
        Ridge.SetFractalType(FastNoiseLite::FractalType_Ridged);
        Ridge.SetFractalOctaves(2);
    }

    double FLandform::Height(FVector Unit, double DetailWeight) const
    {
        const FPointM P = ToPointM(Unit * Radius);
        const double Zone = NoiseAt(Region, P);
        const double Mountain = FMath::SmoothStep(.05, .55, Zone);
        const double Basin = FMath::SmoothStep(.1, .65, -Zone);
        // 平原保留缓坡，盆底整体下沉。脊线直接用 Ridged 的 [-1,1] 输出。
        double H = Relief * (.08 * Zone - .42 * Basin + (.08 + .10 * Mountain) * NoiseAt(Rolling, P));
        if (Mountain > 0.)
            H += Mountain * RidgeHeight * (.5 + .5 * NoiseAt(Ridge, P));
        if (DetailWeight > 0.)
            H += DetailWeight * (.18 + .52 * Mountain) * NoiseAt(Detail, P);
        return H;
    }
}
