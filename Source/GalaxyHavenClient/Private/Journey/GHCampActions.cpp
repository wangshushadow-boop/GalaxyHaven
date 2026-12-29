#include "Journey/GHCampActions.h"
#include "Quest/GHQuestPlans.h"
#include "Production/GHProductionPlans.h"
#include "Combat/GHTrainingBeast.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Data/GHOfferCatalog.h"
#include "Inventory/GHItemCatalog.h"

namespace GH::Camp
{
    using A = EGHAction;

    bool CanCommand(TWeakObjectPtr<UGHJourney> Journal, A Command)
    {
        if (!Journal.IsValid() || Journal->LastRequest().Id > Journal->Last().Id) return false;
        if (Command == A::Collect) return GH::Production::CanCollectOrder(Journal->State().Order.Stage);
        if (Command == A::Hunt) return Journal->State().Quest.CanSummon();
        if (Command != A::Guard && Command != A::MultiHit) return true;
        const auto* Camp = Journal->State().Camp.Get();
        return IsValid(Camp) && IsValid(Camp->Beast) && Camp->Beast->Health() > 0;
    }

    int32 CatalogVersion(A Command, const AGHGalaxyGameState* Game)
    {
        if (!Game) return 0;
        if (Command == A::Learn || Command == A::Dash) return Game->Catalogs().Skills().Version;
        if (Command == A::Accept) return Game->Catalogs().Quests().Version;
        if (Command == A::CraftRecipe && (!Game->Catalogs().ItemVersion() ||
            Game->Catalogs().ItemVersion() != Pack::ItemCatalogVersion())) return 0;
        return Game->Catalogs().Offers().For(Command).Version;
    }

    bool FEntryAction::Enabled() const
    {
        if (!CanCommand(Journal, Command)) return false;
        const auto& Progress = Journal->State();
        if (Command == A::StartRecipe || Command == A::BuildMill)
        {
            if (!GH::Production::CanStartOrder(Progress.Order.Stage)) return false;
            const auto* Station = Progress.Mill.Get();
            if (Command == A::BuildMill && IsValid(Station)) return false;
            if (FacilityId && (!IsValid(Station) || Station->FacilityId != FacilityId)) return false;
        }
        const auto* World = Journal->GetWorld();
        const auto* Game = World->GetGameState<AGHGalaxyGameState>();
        if (!Game || CatalogVersion(Command, Game) != Version) return false;
        if (Command == A::Learn || Command == A::Dash) return true;
        if (Command == A::Accept) return GH::Quests::CheckAcceptQuest(Progress.Quest, Id) == EGHResult::Success;
        return Offers::QuoteVersion(Command, World) == Quote;
    }

    void FEntryAction::Submit() const
    {
        if (Enabled()) Journal->SendDefinition(Command, Id);
    }
}
