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
        double Suitability = 0.; // 天然生境的连续评分，各物种共用。
    };

    struct FHabitatStats
    {
        int32 Reserved = 0;
        int32 Water = 0;
        int32 Steep = 0;
    };

    // 出生和迈步使用同一坡度。初始地貌不够平时不分配天然巢位。
    double FieldSupport(const Planet::FHomeTerrain& Field, FVector FootM);
    // 只按初始地貌筛选，保留球网编号。当前地表和占用由实际落点探测确认。
    TArray<FWildSite> BuildHabitats(const Planet::FHomeTerrain& Field,
        TConstArrayView<Planet::FSurfaceSite> Samples, FHabitatStats* Stats = nullptr);
    double WeightFor(EHabitat Habitat, const FGHMonsterDefinition& Monster);
}
