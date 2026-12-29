#pragma once

#include "Galaxy/GalaxyMap.h"
#include "Planet/GHPlanetSpace.h"

THIRD_PARTY_INCLUDES_START
#include <FastNoiseLite.h>
THIRD_PARTY_INCLUDES_END

namespace GH::Planet
{
    // 地貌、降雨和矿层各用独立的种子键，尺度以米为单位。
    inline FastNoiseLite MakePlanetNoise(uint32 Seed, const char* Key, double ScaleM)
    {
        FastNoiseLite Noise(static_cast<int32>(Galaxy::Sample(Seed, Key)));
        Noise.SetFrequency(float(1. / ScaleM));
        Noise.SetNoiseType(FastNoiseLite::NoiseType_OpenSimplex2S);
        return Noise;
    }

    inline double NoiseAt(const FastNoiseLite& Noise, FPointM P)
    {
        return Noise.GetNoise(float(P[0]), float(P[1]), float(P[2]));
    }
}
