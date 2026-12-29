#include "AI/GHWildDistribution.h"
#include "Journey/GHQuestCatalog.h"

namespace GH::AI
{
    using namespace GH::Planet;

    TOptional<FPopulationSpec> MakePopulation(uint32 Seed, const FPopulationRules& Rules,
        TConstArrayView<int32> SortedSpecies)
    {
        if (Rules.MinCount < 1 || Rules.MinCount > Rules.MaxCount || Rules.MaxCount > 64 ||
            SortedSpecies.IsEmpty() || SortedSpecies[0] <= 0) return {};
        for (int32 I = 1; I < SortedSpecies.Num(); ++I)
            if (SortedSpecies[I] <= SortedSpecies[I - 1]) return {};

        return FPopulationSpec{
            FRandomStream(int32(SiteTicket(Seed, "count"))).RandRange(Rules.MinCount, Rules.MaxCount),
            FRandomStream(int32(SiteTicket(Seed, "first"))).RandRange(0, SortedSpecies.Num() - 1)};
    }

    TOptional<FWildOrders> BuildOrders(TArray<FWildSite> Sites, const FGHQuestCatalog& Catalog,
        TConstArrayView<int32> Species, uint32 Seed, uint32 Round)
    {
        FWildOrders Orders;
        TMap<int32, int32> Index;
        Index.Reserve(Sites.Num());
        for (int32 I = 0; I < Sites.Num(); ++I)
        {
            const auto& Site = Sites[I];
            if (Site.Surface.AreaM2 <= 0. || !FMath::IsWithinInclusive(Site.Suitability, 0., 1.)) return {};
            Index.Add(Site.Surface.Id, I);
        }

        TArray<FSiteWeight> Weights;
        Weights.Reserve(Sites.Num());
        for (const int32 Id : Species)
        {
            const auto* Monster = Catalog.FindMonster(Id);
            if (!Monster || Monster->Site != EGHMonsterSite::Field) return {};
            Weights.Reset();
            for (const auto& Site : Sites)
            {
                const uint32 Keys[] = {Round, uint32(Id), uint32(Site.Surface.Id)};
                const double Weight = Site.Surface.AreaM2 * Site.Suitability * WeightFor(Site.Habitat, *Monster);
                Weights.Add({Site.Surface.Id, SiteTicket(Seed, "rank", Keys), Weight});
            }
            auto Ranked = RankSites(Weights);
            if (!Ranked) return {};
            for (int32& Value : *Ranked) Value = Index.FindChecked(Value);
            Orders.ByMonster.Add(Id, MoveTemp(*Ranked));
        }
        Orders.Sites = MoveTemp(Sites);
        return Orders;
    }

    TOptional<FPlacement> SelectSite(FPlacementBatch& Batch, int32 MonsterId, int32 Index,
        TConstArrayView<FVector> OccupiedUp, TFunctionRef<bool(const FSurfaceSite&)> Visible)
    {
        auto& Stats = Batch.Stats;
        const auto* Order = Batch.Orders ? Batch.Orders->ByMonster.Find(MonsterId) : nullptr;
        if (!Order || Index < 0 || Index >= Batch.Count)
        {
            ++Stats.Invalid;
            return {};
        }

        // 同一排名只走一遍。首槽最多检查四次主路视线，遮挡时仍可用作普通外围巢。
        TOptional<FPlacement> Choice;
        const bool bPreferRing = Index < Batch.Quota();
        int32 Checks = 0;
        for (const int32 I : *Order)
        {
            if (!Batch.Orders->Sites.IsValidIndex(I))
            {
                ++Stats.Invalid;
                return {};
            }
            const auto& Site = Batch.Orders->Sites[I].Surface;
            const bool bRing = bPreferRing && FPopulationRules::InRing(Site);
            const bool bTrail = Index == 0 && bRing && Site.ApproachArcM * 100. <= Batch.DetectionCm &&
                Site.ApproachUp.IsNormalized();
            const bool bUpgrade = !Choice || (bRing && !FPopulationRules::InRing(Choice->Site));
            if (!bUpgrade && !bTrail) continue;
            const auto Clear = MeetsSpacing(Site.FootM.GetSafeNormal(), OccupiedUp, Batch.RadiusM, FPopulationRules::GapM);
            if (!Clear)
            {
                ++Stats.Invalid;
                return {};
            }
            if (!*Clear)
            {
                ++Stats.Spacing;
                continue;
            }
            if (bUpgrade) Choice = FPlacement{Site, false};
            if (!bPreferRing || (Index != 0 && bRing)) break;
            if (!bTrail) continue;
            ++Stats.TrailChecks;
            if (Visible(Site))
            {
                Choice = FPlacement{Site, true};
                break;
            }
            if (++Checks == 4) break;
        }
        if (Choice)
        {
            ++Stats.Selected;
            Stats.Priority += bPreferRing && FPopulationRules::InRing(Choice->Site);
            Stats.Trail += Choice->bTrail;
        }
        return Choice;
    }
}
