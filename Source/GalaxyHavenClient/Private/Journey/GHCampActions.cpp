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
        if (Command != A::Guard && Command != A::MultiHit) return true;
        const auto* Camp = Journal->State().Camp.Get();
        return IsValid(Camp) && IsValid(Camp->Beast) && Camp->Beast->Health() > 0;
    }

    int32 CatalogVersion(A Command, const AGHGalaxyGameState* Game)
    {
        if (!Game) return 0;
        if (Command == A::Learn || Command == A::Dash) return Game->GetSkillCatalog().Version;
        if (Command == A::Accept) return Game->GetQuestCatalog().Version;
        return Game->GetJourneyCatalog().Version;
    }

    bool FEntryAction::Enabled() const
    {
        if (!CanCommand(Journal, Command)) return false;
        const auto& Progress = Journal->State();
        if (Command == A::StartRecipe || Command == A::BuildMill)
        {
            if (Progress.Order != EGHOrder::Idle && Progress.Order != EGHOrder::Collected) return false;
            const auto* Station = Progress.Mill.Get();
            if (Command == A::BuildMill && IsValid(Station)) return false;
            if (FacilityId && (!IsValid(Station) || Station->FacilityId != FacilityId)) return false;
        }
        const auto* World = Journal->GetWorld();
        const auto* Game = World->GetGameState<AGHGalaxyGameState>();
        if (!Game || CatalogVersion(Command, Game) != Version) return false;
        if (Command == A::Learn || Command == A::Dash) return true;
        if (Command == A::Accept)
            return (Progress.Quest == EGHQuest::Available || Progress.Quest == EGHQuest::Claimed) &&
                !Progress.ClaimedQuests.Contains(Id);
        return Journey::QuoteVersion(Command, World) == Quote;
    }

    void FEntryAction::Submit() const
    {
        if (!Enabled()) return;
        if (Command == A::Learn || Command == A::Dash) Journal->SendSkill(Command, Id);
        else if (Command == A::Accept) Journal->SendQuest(Id);
        else Journal->SendDefinition(Command, Id);
    }
}
