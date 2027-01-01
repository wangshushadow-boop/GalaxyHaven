#include "Journey/GHCampActions.h"
#include "Home/GHHome.h"
#include "Journey/GHJourneyPlans.h"
#include "Quest/GHQuestPlans.h"
#include "Players/GHProgressPlans.h"
#include "Production/GHProductionPlans.h"
#include "Combat/GHTrainingBeast.h"
#include "Engine/World.h"
#include "Planet/GHPlanetCharacter.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Data/GHOfferCatalog.h"
#include "Inventory/GHItemCatalog.h"
#include "Inventory/GHInventoryComponent.h"

namespace GH::Camp
{
    using A = EGHAction;

    const FGHWorkplace* FWorkPreview::Place(const AGHPlanetCharacter& Actor, const FGHJournal& Journal)
    {
        if (Frame != GFrameCounter || AccessRevision != Journal.Revision)
        {
            Frame = GFrameCounter;
            AccessRevision = Journal.Revision;
            Displayed = Selected;
            Access = Production::WorkOption(&Actor, Journal, {}, 0, Selected, &Displayed);
        }
        // 碰撞加载可能改变工位表，只在查询完成后按编号取回目标。
        const auto* Site = Journal.Production.Find(Displayed);
        return AccessRevision == Journal.Revision && Site && Site->Selectable() ? Site : nullptr;
    }

    bool FWorkPreview::CanCycle(const FGHJournal& Journal) const
    {
        return Journal.Production.Places.ContainsByPredicate(
            [this](const auto& Site){ return Site.Id != Displayed && Site.Selectable(); });
    }

    void FWorkPreview::Cycle(const FGHJournal& Journal)
    {
        const auto& Places = Journal.Production.Places;
        const int32 At = Places.IndexOfByPredicate([this](const auto& Site){ return Site.Id == Displayed; });
        for (int32 I = 1; I <= Places.Num(); ++I)
        {
            const auto& Next = Places[(At + I) % Places.Num()];
            if (!Next.Selectable()) continue;
            Selected = Next.Id;
            AccessRevision = 0;
            return;
        }
    }

    int32 FWorkPreview::Confirm(const FVisit& Visit)
    {
        // 即使同帧也要重新查询。原工位或实例失效时，不能改向另一台机器下单。
        const auto* Pawn = Visit.Resolve();
        const auto* Station = Access.Selected<AGHFieldStation>();
        if (!Pawn || !Station || AccessRevision != Visit.Journal->State().Revision) return INDEX_NONE;
        const int32 Id = Displayed;
        Frame = MAX_uint64;
        if (!Place(*Pawn, Visit.Journal->State()) || Displayed != Id || Access.Selected<AGHFieldStation>() != Station)
            return INDEX_NONE;
        Selected = Id;
        return Id;
    }

    EGHResult FWorkPreview::Check(const FVisit& Visit, A Command, int32 RecipeId)
    {
        using R = EGHResult;
        const auto* Pawn = Visit.Resolve();
        if (!Pawn) return R::Stale;
        const auto& Journal = *Visit.Journal.Get();
        const auto& State = Journal.State();
        const auto* Site = Place(*Pawn, State);
        if (!Site || Visit.Resolve() != Pawn || !State.CanAdvance(Command)) return R::Stale;
        if (Production::WorkVerb(Command) != Access.Verb) return Command == A::Collect ? R::NotReady : R::Busy;
        const auto* Station = Access.Selected<AGHFieldStation>();
        if (!Station || (Command == A::StartRecipe && !RecipeId)) return Access.Status();

        const auto* Component = Journal.GetOwner()->FindComponentByClass<UGHInventoryComponent>();
        const auto* World = Journal.GetWorld();
        const auto* Game = World ? World->GetGameState<AGHGalaxyGameState>() : nullptr;
        if (!Component || !Game) return R::NotReady;
        const auto& Stock = Component->GetSnapshot();
        const auto* Recipes = Command == A::StartRecipe ? &Game->Catalogs().Offers().Recipes : nullptr;
        const FInputs Current{State.Revision, Stock.Revision, Stock.Layout.Version,
            Site->Id, Recipes ? Recipes->Version : 0, Offers::QuoteVersion(Command, World)};
        if (Inputs != Current)
        {
            Inputs = Current;
            Results.Reset();
        }
        if (const auto* Known = Results.Find(RecipeId)) return *Known;
        auto Bag = Stock;
        auto Candidate = *Site;
        const auto Result = Production::PlanOrder(Command, Recipes ? Recipes->Find(RecipeId) : nullptr,
            Station->FacilityId, Bag, Candidate.Order, World);
        return Results.Add(RecipeId, Result == R::Success ?
            Inventory::InventoryResult(State.PendingGrants(&Candidate).Check(Bag)) : Result);
    }

    AGHPlanetCharacter* FVisit::Resolve() const
    {
        return Journal.IsValid() ? Actor.Resolve(Journal->GetOwner()) : nullptr;
    }

    bool FVisit::CanCommand(A Command, FWorkPreview* Preview, int32 Id) const
    {
        const auto* Pawn = Resolve();
        if (!Pawn || Journal->AwaitingReceipt()) return false;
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
                Preview->Check(*this, Command, Id) == EGHResult::Success;
        if (Command == A::StockCraft) return Journal->State().CanAdvance(Command);
        if (Command == A::Dash || Command == A::Open || Command == A::BuildMill) return true;
        const auto* Camp = Journal->State().Camp.Get();
        if (!IsValid(Camp)) return false;
        if (Command == A::Guard || Command == A::MultiHit)
            return IsValid(Camp->Beast) && Camp->Beast->Health() > 0;
        if (Command != A::Hunt) return Camp->InRange(*Pawn);
        return Journal->State().Quest.CanSummon() && AGHFieldStation::AtTraining(*Pawn);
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
        const auto Journal = Visit.Journal;
        const auto* World = Visit.Resolve() ? Journal->GetWorld() : nullptr;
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
        if (!Visit.CanCommand(Command, Preview, Id)) return false;
        if (Command == A::Collect) return true;
        const auto Journal = Visit.Journal;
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
        if (Command == A::StartRecipe || Command == A::Collect)
        {
            const int32 Site = Preview ? Preview->Confirm(Visit) : INDEX_NONE;
            if (Site != INDEX_NONE && Enabled(Preview)) Visit.Journal->SendWork(Site, Id);
        }
        else if (Enabled()) Visit.Journal->SendDefinition(Command, Id);
    }
}
