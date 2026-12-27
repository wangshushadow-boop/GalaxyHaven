#pragma once

#include "Planet/GHEnvironment.h"

struct FGHPlanetTemplateRow;

namespace GH::Planet
{
    class FHomeTerrain;
    class FHomeClimate;

    TArray<FTree> GrowForest(const FHomeTerrain& Field, const FHomeClimate& Climate,
        const FGHPlanetTemplateRow& Config, uint32 Seed);
    void LogForestDistribution(const FHomeTerrain& Field, const FHomeClimate& Climate);
    uint32 ForestCRC(TConstArrayView<FTree> Trees, uint32 ClimateCRC);
}
