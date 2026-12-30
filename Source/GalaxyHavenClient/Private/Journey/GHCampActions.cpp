#include "Journey/GHCampActions.h"
#include "Home/GHHome.h"
#include "Journey/GHJourneyPlans.h"
#include "Quest/GHQuestPlans.h"
#include "Players/GHProgressPlans.h"
#include "Production/GHProductionPlans.h"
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

    const FGHWorkplace& FWorkPreview::Place(const FGHJournal& Journal) const
    {
        if (const auto* Site = Journal.Production.Find(Selected); Site && Site->Selectable()) return *Site;
        const auto& Places = Journal.Production.Places;
        for (int32 I = Places.Num() - 1; I > 0; --I)
            if (Places[I].Selectable()) return Places[I];
        return Places[0];
    }

    void FWorkPreview::Cycle(const FGHJournal& Journal)
    {
        const auto& Places = Journal.Production.Places;
        int32 Index = int32(&Place(Journal) - Places.GetData());
        do Index = (Index + 1) % Places.Num(); while (!Places[Index].Selectable());
        Selected = Places[Index].Id;
        AccessRevision = 0;
    }

    EGHResult FWorkPreview::Check(const UGHJourney& Journal, A Command, int32 RecipeId)
    {
        using R = EGHResult;
        const auto& State = Journal.State();
        const auto& Site = Place(State);
        const auto Active = Production::IsOrderIdle(Site.Order.Stage) ? A::StartRecipe : A::Collect;
        if (Command != Active) return Command == A::Collect ? R::NotReady : R::Busy;
        if (!State.CanAdvance(Command)) return R::Stale;
        const auto* Player = Cast<APlayerController>(Journal.GetOwner());
        if (!Player) return R::NotReady;
        if (Frame != GFrameCounter || AccessRevision != State.Revision)
        {
            Frame = GFrameCounter;
            AccessRevision = State.Revision;
            Access = Production::WorkOption(Player->GetPawn<AGHPlanetCharacter>(), State, Active, 0, Site.Id);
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
            Site.Id, Recipes ? Recipes->Version : 0, Offers::QuoteVersion(Command, World)};
        if (Inputs != Current)
        {
            Inputs = Current;
            Results.Reset();
        }
        if (const auto* Known = Results.Find(RecipeId)) return *Known;
        auto Bag = Stock;
        auto Candidate = Site;
        const auto Result = Production::PlanOrder(Command, Recipes ? Recipes->Find(RecipeId) : nullptr,
            Station->FacilityId, Bag, Candidate.Order, World);
        return Results.Add(RecipeId, Result == R::Success ?
            Inventory::InventoryResult(State.PendingGrants(&Candidate).Check(Bag)) : Result);
    }

    bool CanCommand(TWeakObjectPtr<UGHJourney> Journal, A Command, FWorkPreview* Preview, int32 Id)
    {
        if (!Journal.IsValid() || Journal->LastRequest().Id > Journal->Last().Id) return false;
        const auto* World = Journal->GetWorld();
        if (!World) return false;
        const auto Role = Planet::Role(*World);
        if (!Journey::StationAllows(Role, Command, Id)) return false;
        if ((Command == A::BuildMill || Command == A::StartRecipe || Command == A::Collect) &&
            !Home::Allowed(*Journal->GetOwner(), EGHHomeRight::Manage)) return false;
        if (Command == A::TurnIn)
        {
            const auto* Game = World->GetGameState<AGHGalaxyGameState>();
            if (!Game || !Journal->State().Quest.Get(Id).CanDeliverAt(Game->GetChart().Generation.PlanetId)) return false;
        }
        if (Command == A::StartRecipe || Command == A::Collect)
            return Preview && (Command == A::Collect || Id > 0) &&
                Preview->Check(*Journal.Get(), Command, Id) == EGHResult::Success;
        if (Command == A::StockCraft) return Journal->State().CanAdvance(Command);
        if (Command == A::Dash || Command == A::Open || Command == A::BuildMill) return true;
        const auto* Camp = Journal->State().Camp.Get();
        if (!IsValid(Camp)) return false;
        if (Command == A::Guard || Command == A::MultiHit)
            return IsValid(Camp->Beast) && Camp->Beast->Health() > 0;
        const auto* PC = Cast<APlayerController>(Journal->GetOwner());
        const auto* Pawn = PC ? PC->GetPawn() : nullptr;
        if (!Pawn) return false;
        if (Command != A::Hunt) return Camp->InRange(*Pawn);
        const auto* Site = Role == EGHPlanetRole::Resource ? AGHFieldStation::StationAt(*World, EGHStationSite::Training) : Camp;
        return Site && Site->InRange(*Pawn) && !Planet::Protected(*World, Pawn->GetActorLocation()) &&
            Journal->State().Quest.CanSummon();
    }

    int32 CatalogVersion(A Command, const AGHGalaxyGameState* Game)
    {
        if (!Game) return 0;
        if (Command == A::Trade && Game->GetChart().Generation.PlanetId.IsEmpty()) return 0;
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
        if (!Game) return EGHResult::Stale;
        const auto Selected = Journey::SelectDefinition(*Game, A::Accept, Id, Version);
        if (Selected.Result != EGHResult::Success) return Selected.Result;
        const auto* Owner = Journal->GetOwner();
        const auto* Bag = Owner ? Owner->FindComponentByClass<UGHInventoryComponent>() : nullptr;
        const auto* Offer = Selected.Quest;
        if (Offer->Kind == EGHQuestKind::Freight)
        {
            if (!Bag) return EGHResult::NotReady;
            auto Stock = Bag->GetSnapshot();
            FGHQuestLog Next;
            const auto Result = Quests::LoadFreight(Journal->State(), *Offer, Game->GetChart().Generation.PlanetId, Stock, Next);
            return Result == EGHResult::Success ? Inventory::InventoryResult(Journal->State().PendingGrants().Check(Stock)) : Result;
        }
        return Players::PlanAcceptance(Journal->State(), Offer, Bag ? &Bag->GetSnapshot() : nullptr);
    }

    bool FEntryAction::Enabled(FWorkPreview* Preview) const
    {
        if (!CanCommand(Journal, Command, Preview, Id)) return false;
        if (Command == A::Accept) return CheckAcceptance() == EGHResult::Success;
        if (Command == A::BuildMill && !Journal->State().CanAdvance(Command)) return false;
        const auto* World = Journal->GetWorld();
        const auto* Game = World->GetGameState<AGHGalaxyGameState>();
        if (!Game || CatalogVersion(Command, Game) != Version) return false;
        if (Command == A::Learn)
        {
            const auto* Skill = Game->Catalogs().Skills().Find(Id);
            return Skill && Journal->State().Quest.Unlocks(Skill->RequiredQuest);
        }
        if (Command == A::Dash) return true;
        return Offers::QuoteVersion(Command, World) == Quote;
    }

    void FEntryAction::Submit(FWorkPreview* Preview) const
    {
        if (!Enabled(Preview)) return;
        if (Command == A::StartRecipe) Journal->SendWork(Preview->Place(Journal->State()).Id, Id);
        else Journal->SendDefinition(Command, Id);
    }
}
