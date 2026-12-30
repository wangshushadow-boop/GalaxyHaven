#include "Journey/GHJourneyPlans.h"
#include "Data/GHOfferCatalog.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Quest/GHQuestCatalog.h"
#include "Planet/GHPlanetCatalog.h"

namespace GH::Journey
{
    bool StationAllows(EGHPlanetRole Site, EGHAction Action, int32 Id)
    {
        using A = EGHAction;
        switch (Action)
        {
        case A::Accept: case A::TurnIn:
            return Id != Quests::FirstVoyage || Site == EGHPlanetRole::Hub;
        case A::Hunt: case A::Guard: case A::MultiHit:
            return Site == EGHPlanetRole::Resource || Site == EGHPlanetRole::TestHome;
        case A::Learn: return Site == EGHPlanetRole::Hub || Site == EGHPlanetRole::TestHome;
        case A::Harvest: case A::Mine: return Site == EGHPlanetRole::TestHome;
        case A::BuildMill: case A::StockCraft: return Planet::IsHome(Site);
        default: return true;
        }
    }

    FSelection SelectDefinition(const AGHGalaxyGameState& State, EGHAction Action, int32 Id,
        TOptional<int32> ExpectedVersion)
    {
        using A = EGHAction;
        using R = EGHResult;
        FSelection Selected;
        const auto Find = [&](const auto& Catalog, auto& Entry)
        {
            Selected.Version = Catalog.Version;
            if (Id <= 0) Selected.Result = R::Invalid;
            else if (ExpectedVersion && (!Catalog.Version || *ExpectedVersion != Catalog.Version))
                Selected.Result = R::Stale;
            else
            {
                Entry = Catalog.Find(Id);
                if (!Entry) Selected.Result = R::Invalid;
            }
        };
        switch (Action)
        {
        // 交单和指定召唤读取私人接单快照，目录调参或下架不影响既有委托。
        case A::TurnIn: case A::Hunt:
            if (Id < 0 || (Action == A::TurnIn && !Id) || ExpectedVersion.Get(0)) Selected.Result = R::Invalid;
            break;
        case A::Accept:
            Find(State.Catalogs().Quests(), Selected.Quest);
            if (Selected.Quest && Selected.Quest->Kind == EGHQuestKind::Craft &&
                !State.Catalogs().Offers().CanProcessAtCamp(Selected.Quest->Material)) Selected.Result = R::NotReady;
            break;
        case A::Learn: case A::Dash:
            Find(State.Catalogs().Skills(), Selected.Skill);
            if (Selected.Skill && !Selected.Skill->Supports(Action)) Selected.Result = R::Invalid;
            break;
        case A::Trade: case A::StartRecipe: case A::CraftRecipe: case A::BuildMill:
            Find(State.Catalogs().Offers().For(Action), Selected.Line);
            if (Selected.Line && !Offers::MatchesAction(Action, *Selected.Line, State.GetChart().Generation.PlanetId))
                Selected.Result = R::Invalid;
            break;
        default:
            if (Id || ExpectedVersion.Get(0)) Selected.Result = R::Invalid;
            break;
        }
        return Selected;
    }
}
