#include "Planet/GHSurfaceSites.h"
#include "Planet/GHPlanetSpace.h"
#include "Galaxy/GalaxyMap.h"
#include "Misc/StringBuilder.h"
#include <gametools/planet/sampling.hpp>

namespace GH::Planet
{
    uint32 SiteTicket(uint32 Seed, FAnsiStringView Purpose, TConstArrayView<uint32> Keys)
    {
        TAnsiStringBuilder<64> Key;
        Key << Purpose;
        for (uint32 Part : Keys) Key << '/' << Part;
        return Galaxy::Sample(Seed, {Key.GetData(), size_t(Key.Len())});
    }

    TOptional<TArray<int32>> RankSites(TConstArrayView<FSiteWeight> Sites)
    {
        TArray<gametools::planet::WeightedSite> Weights;
        Weights.Reserve(Sites.Num());
        for (const auto& Site : Sites)
        {
            if (Site.Id < 0) return {};
            Weights.Add({uint32(Site.Id), Site.Ticket, Site.Weight});
        }
        const auto Order = gametools::planet::weighted_order({Weights.GetData(), size_t(Weights.Num())});
        if (!Order) return {};
        TArray<int32> Result;
        Result.Reserve(int32(Order->size()));
        for (uint32 Id : *Order) Result.Add(int32(Id));
        return Result;
    }

    TOptional<bool> MeetsSpacing(FVector Up, TConstArrayView<FVector> OccupiedUp, double RadiusM, double GapM)
    {
        TArray<FPointM, TInlineAllocator<64>> Occupied;
        Occupied.Reserve(OccupiedUp.Num());
        for (FVector Point : OccupiedUp) Occupied.Add(ToPointM(Point));
        const auto Clear = gametools::planet::meets_spacing(ToPointM(Up),
            {Occupied.GetData(), size_t(Occupied.Num())}, RadiusM, GapM);
        if (!Clear) return {};
        return *Clear;
    }
}
