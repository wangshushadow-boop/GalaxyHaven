#include "Journey/GHCampActions.h"
#include "Quest/GHQuestPlans.h"
#include "Production/GHProductionPlans.h"
#include "Combat/GHTrainingBeast.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Planet/GHPlanetCharacter.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Data/GHOfferCatalog.h"
#include "Inventory/GHItemCatalog.h"

namespace GH::Camp
{
    using A = EGHAction;

    Interaction::FOption WorkOption(const UGHJourney& Journal, A Command)
    {
        const auto* Player = Cast<APlayerController>(Journal.GetOwner());
        return Production::WorkOption(Player ? Player->GetPawn<AGHPlanetCharacter>() : nullptr,
            Journal.State(), Command);
    }

    bool CanCommand(TWeakObjectPtr<UGHJourney> Journal, A Command)
    {
        if (!Journal.IsValid() || Journal->LastRequest().Id > Journal->Last().Id) return false;
        if (Command == A::Collect) return WorkOption(*Journal.Get(), Command).Available();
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

    bool FEntryAction::Enabled(const Interaction::FOption* Preview) const
    {
        if (!CanCommand(Journal, Command)) return false;
        const auto& Progress = Journal->State();
        if (Command == A::StartRecipe)
        {
            const auto Option = Preview ? *Preview : WorkOption(*Journal.Get(), Command);
            const auto* Station = Option.Selected<AGHFieldStation>();
            if (!Station || !Station->SupportsRecipe(FacilityId)) return false;
        }
        if (Command == A::BuildMill && (!Production::CanStartOrder(Progress.Order.Stage) || IsValid(Progress.Mill))) return false;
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
