#include "Journey/GHCampActions.h"
#include "Combat/GHTrainingBeast.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Journey/GHJourneyPlans.h"

namespace GH::Camp
{
    using A = EGHAction;

    bool CanCommand(TWeakObjectPtr<UGHJourney> Journal, A Command)
    {
        if (!Journal.IsValid() || Journal->LastRequest().Id > Journal->Last().Id) return false;
        if (Command == A::Collect) return Journey::CanCollectOrder(Journal->State().Order.Stage);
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
        return Game->Catalogs().Journey().Version;
    }

    bool FEntryAction::Enabled() const
    {
        if (!CanCommand(Journal, Command)) return false;
        const auto& Progress = Journal->State();
        if (Command == A::StartRecipe || Command == A::BuildMill)
        {
            if (!Journey::CanStartOrder(Progress.Order.Stage)) return false;
            const auto* Station = Progress.Mill.Get();
            if (Command == A::BuildMill && IsValid(Station)) return false;
            if (FacilityId && (!IsValid(Station) || Station->FacilityId != FacilityId)) return false;
        }
        const auto* World = Journal->GetWorld();
        const auto* Game = World->GetGameState<AGHGalaxyGameState>();
        if (!Game || CatalogVersion(Command, Game) != Version) return false;
        if (Command == A::Learn || Command == A::Dash) return true;
        if (Command == A::Accept)
            return (Progress.Quest.Stage == EGHQuest::Available || Progress.Quest.Stage == EGHQuest::Claimed) &&
                !Progress.Quest.Claimed.Contains(Id);
        return Journey::QuoteVersion(Command, World) == Quote;
    }

    void FEntryAction::Submit() const
    {
        if (Enabled()) Journal->SendDefinition(Command, Id);
    }
}
