#include "Data/GHOfferCatalog.h"
#include "Debug/GHDebug.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"

const FGHOfferCatalog& FGHOffers::For(EGHAction Action) const
{
    switch (Action)
    {
    case EGHAction::Trade: return Shops;
    case EGHAction::BuildMill: return Facilities;
    case EGHAction::CraftRecipe: case EGHAction::StartRecipe: return Recipes;
    default:
        static const FGHOfferCatalog Empty;
        return Empty;
    }
}

namespace GH::Offers
{
    using P = EGHParam;

    int64 QuoteVersion(EGHAction Action, const UWorld* World, int32 CatalogVersion)
    {
        // 每类报价只检查自身领域版本。取消、松键和已开工单不依赖当前价格。
        if (!World) return RulesVersion;
        P Id;
        switch (Action)
        {
        case EGHAction::Trade: Id = P::BuyMetalPrice; break;
        case EGHAction::StartRecipe: case EGHAction::CraftRecipe: Id = P::OrderWood; break;
        case EGHAction::BuildMill: Id = P::MillWood; break;
        case EGHAction::Learn: case EGHAction::Accept: return int64(RulesVersion) + CatalogVersion;
        default: return RulesVersion;
        }
        if (World->GetNetMode() == NM_Client)
        {
            const auto* Game = World->GetGameState<AGHGalaxyGameState>();
            if (!Game) return RulesVersion;
            return int64(RulesVersion) + Game->Catalogs().Offers().For(Action).Revision;
        }
        const auto* Store = World->GetSubsystem<UGHDebugTuning>();
        return Store ? int64(RulesVersion) + Store->Revision(Id) : RulesVersion;
    }

    const FGHOffer* ResolveDefinition(EGHAction Action, int32 Id, const UWorld* World)
    {
        const auto* Game = World ? World->GetGameState<AGHGalaxyGameState>() : nullptr;
        return Game ? ResolveDefinition(Action, Id, Game->Catalogs().Offers()) : nullptr;
    }

    const FGHOffer* ResolveDefinition(EGHAction Action, int32 Id, const FGHOffers& Entries)
    {
        const auto* Line = Entries.For(Action).Find(Id);
        return Line && MatchesAction(Action, *Line) ? Line : nullptr;
    }

    bool MatchesAction(EGHAction Action, const FGHOffer& Line)
    {
        using K = EGHOfferKind;
        switch (Action)
        {
        case EGHAction::Trade: return Line.IsTrade();
        case EGHAction::StartRecipe: return Line.Kind == K::Work;
        case EGHAction::BuildMill: return Line.Kind == K::Facility;
        case EGHAction::CraftRecipe: return Line.Kind == K::Craft;
        default: return false;
        }
    }
}
