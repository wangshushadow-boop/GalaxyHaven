#pragma once

#include "CoreMinimal.h"
#include "Planet/GHSurfaceSites.h"

struct FGHMonsterDefinition;
namespace GH::Planet { class FHomeTerrain; }

namespace GH::AI
{
    enum class EHabitat : uint8 { Open, Grove, Bank, Highland };

    struct FWildSite
    {
        Planet::FSurfaceSite Surface;
        EHabitat Habitat = EHabitat::Open;
    };

    struct FHabitatStats
    {
        int32 Reserved = 0;
        int32 Water = 0;
    };

    // 只按初始地貌筛选，保留球网编号。当前地表和占用由实际落点探测确认。
    TArray<FWildSite> BuildHabitats(const Planet::FHomeTerrain& Field,
        TConstArrayView<Planet::FSurfaceSite> Samples, FHabitatStats* Stats = nullptr);
    double WeightFor(EHabitat Habitat, const FGHMonsterDefinition& Monster);
}
