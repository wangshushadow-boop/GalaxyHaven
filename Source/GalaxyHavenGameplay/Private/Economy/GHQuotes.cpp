#include "Data/GHOfferRules.h"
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
    // 每个领域共用一次修订号，领域内允许更换或删除具体商品。
    int32 TuningRevision(const UWorld* World, EGHAction Action)
    {
        const auto* Store = World ? World->GetSubsystem<UGHDebugTuning>() : nullptr;
        if (!Store) return 0;
        const auto First = [](const TCHAR* Domain)
        {
            for (const auto& Def : Debug::Definitions())
                if (Def.Field != EGHOfferField::None && !FCString::Strcmp(Def.Domain, Domain)) return Def.Id;
            return EGHParam::Invalid;
        };
        static const auto Shops = First(TEXT("Economy"));
        static const auto Recipes = First(TEXT("Crafting"));
        static const auto Facilities = First(TEXT("Facility"));
        const auto Id = Action == EGHAction::Trade ? Shops : Action == EGHAction::BuildMill ? Facilities : Recipes;
        return Id == EGHParam::Invalid ? 0 : Store->Revision(Id);
    }

    int64 QuoteVersion(EGHAction Action, const UWorld* World, int32 CatalogVersion)
    {
        if (!World) return RulesVersion;
        switch (Action)
        {
        case EGHAction::Trade: case EGHAction::StartRecipe: case EGHAction::CraftRecipe: case EGHAction::BuildMill:
            break;
        case EGHAction::Learn: case EGHAction::Accept: return int64(RulesVersion) + CatalogVersion;
        default: return RulesVersion;
        }
        if (World->GetNetMode() != NM_Client) return int64(RulesVersion) + TuningRevision(World, Action);
        const auto* Game = World->GetGameState<AGHGalaxyGameState>();
        return int64(RulesVersion) + (Game ? Game->Catalogs().Offers().For(Action).Revision : 0);
    }

    const FGHOffer* ResolveDefinition(EGHAction Action, int32 Id, const UWorld* World)
    {
        const auto* Game = World ? World->GetGameState<AGHGalaxyGameState>() : nullptr;
        return Game ? ResolveDefinition(Action, Id, Game->Catalogs().Offers(), Game->GetChart().Generation.PlanetId) : nullptr;
    }

    const FGHOffer* ResolveDefinition(EGHAction Action, int32 Id, const FGHOffers& Entries, const FString& PlanetId)
    {
        const auto* Line = Entries.For(Action).Find(Id);
        return Line && MatchesAction(Action, *Line, PlanetId) ? Line : nullptr;
    }

    bool MatchesAction(EGHAction Action, const FGHOffer& Line, const FString& PlanetId)
    {
        using K = EGHOfferKind;
        switch (Action)
        {
        case EGHAction::Trade: return Line.IsTrade() && Line.AvailableAt(PlanetId);
        case EGHAction::StartRecipe: return Line.Kind == K::Work;
        case EGHAction::BuildMill: return Line.Kind == K::Facility;
        case EGHAction::CraftRecipe: return Line.Kind == K::Craft;
        default: return false;
        }
    }
}
