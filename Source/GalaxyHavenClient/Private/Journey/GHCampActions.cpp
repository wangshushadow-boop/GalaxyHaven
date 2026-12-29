#include "Journey/GHCampActions.h"
#include "Players/GHProgressPlans.h"
#include "Production/GHProductionPlans.h"
#include "Players/GHInventoryReservations.h"
#include "Combat/GHTrainingBeast.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Planet/GHPlanetCharacter.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Data/GHOfferCatalog.h"
#include "Inventory/GHItemCatalog.h"
#include "Inventory/GHInventoryComponent.h"

namespace GH::Camp
{
    using A = EGHAction;

    EGHResult FWorkPreview::Check(const UGHJourney& Journal, A Command, int32 RecipeId)
    {
        using R = EGHResult;
        const auto& State = Journal.State();
        const auto Active = Production::CanStartOrder(State.Order.Stage) ? A::StartRecipe : A::Collect;
        if (Command != Active) return Command == A::Collect ? R::NotReady : R::Busy;
        if (!State.CanAdvance(Command)) return R::Stale;
        const auto* Player = Cast<APlayerController>(Journal.GetOwner());
        if (!Player) return R::NotReady;
        if (Frame != GFrameCounter || AccessRevision != State.Revision)
        {
            Frame = GFrameCounter;
            AccessRevision = State.Revision;
            Access = Production::WorkOption(Player->GetPawn<AGHPlanetCharacter>(), State, Active);
        }
        const auto* Station = Access.Selected<AGHFieldStation>();
        if (!Station || (Active == A::StartRecipe && !RecipeId)) return Access.Status();

        const auto* Component = Player->FindComponentByClass<UGHInventoryComponent>();
        const auto* World = Journal.GetWorld();
        const auto* Game = World ? World->GetGameState<AGHGalaxyGameState>() : nullptr;
        if (!Component || !Game) return R::NotReady;
        const auto& Stock = Component->GetSnapshot();
        const auto* Recipes = Command == A::StartRecipe ? &Game->Catalogs().Offers().Recipes : nullptr;
        const FInputs Current{State.Revision, Stock.Revision, Stock.Layout.Version,
            Station->FacilityId, Recipes ? Recipes->Version : 0, Offers::QuoteVersion(Command, World)};
        if (Inputs != Current)
        {
            Inputs = Current;
            Results.Reset();
        }
        if (const auto* Known = Results.Find(RecipeId)) return *Known;
        auto Bag = Stock;
        auto Order = State.Order;
        const auto Result = Production::PlanOrder(Command, Recipes ? Recipes->Find(RecipeId) : nullptr,
            Station->FacilityId, Bag, Order, World);
        return Results.Add(RecipeId, Result == R::Success ? Players::CheckInventory(Bag, State.Quest, Order) : Result);
    }

    bool CanCommand(TWeakObjectPtr<UGHJourney> Journal, A Command, FWorkPreview* Preview, int32 RecipeId)
    {
        if (!Journal.IsValid() || Journal->LastRequest().Id > Journal->Last().Id) return false;
        if (Command == A::StartRecipe || Command == A::Collect)
        {
            if (Command == A::StartRecipe && !RecipeId) return false;
            // 点击时不传面板缓存，按此刻的目标与库存复核。
            const auto Status = Preview ? Preview->Check(*Journal.Get(), Command, RecipeId) :
                FWorkPreview{}.Check(*Journal.Get(), Command, RecipeId);
            return Status == EGHResult::Success;
        }
        if (Command == A::StockCraft) return Journal->State().CanAdvance(Command);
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
        if ((Command == A::CraftRecipe || Command == A::StartRecipe) && (!Game->Catalogs().ItemVersion() ||
            Game->Catalogs().ItemVersion() != Pack::ItemCatalogVersion())) return 0;
        return Game->Catalogs().Offers().For(Command).Version;
    }

    EGHResult FEntryAction::CheckAcceptance() const
    {
        const auto* World = Journal.IsValid() ? Journal->GetWorld() : nullptr;
        const auto* Game = World ? World->GetGameState<AGHGalaxyGameState>() : nullptr;
        if (!Game || CatalogVersion(A::Accept, Game) != Version) return EGHResult::Stale;
        const auto* Owner = Journal->GetOwner();
        const auto* Bag = Owner ? Owner->FindComponentByClass<UGHInventoryComponent>() : nullptr;
        return Players::PlanAcceptance(Journal->State(), Game->Catalogs().Quests().Find(Id),
            Bag ? &Bag->GetSnapshot() : nullptr);
    }

    bool FEntryAction::Enabled(FWorkPreview* Preview) const
    {
        if (!CanCommand(Journal, Command, Preview, Id)) return false;
        if (Command == A::Accept) return CheckAcceptance() == EGHResult::Success;
        const auto& Progress = Journal->State();
        if (Command == A::BuildMill && (!Production::CanStartOrder(Progress.Order.Stage) || IsValid(Progress.Mill))) return false;
        const auto* World = Journal->GetWorld();
        const auto* Game = World->GetGameState<AGHGalaxyGameState>();
        if (!Game || CatalogVersion(Command, Game) != Version) return false;
        if (Command == A::Learn || Command == A::Dash) return true;
        return Offers::QuoteVersion(Command, World) == Quote;
    }

    void FEntryAction::Submit() const
    {
        if (Enabled()) Journal->SendDefinition(Command, Id);
    }
}
