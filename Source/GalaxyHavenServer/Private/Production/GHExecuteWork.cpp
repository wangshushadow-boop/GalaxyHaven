#include "Production/GHProductionService.h"
#include "Action/GHMotionCommands.h"
#include "Data/GHOfferCatalog.h"
#include "Facility/GHFieldStation.h"
#include "Production/GHProductionPlans.h"
#include "Players/GHPlayerSession.h"
#include "AI/GHWorkBoard.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Inventory/GHInventoryComponent.h"
#include "Action/GHPlayerTransactions.h"
#include "Planet/GHPlanetCharacter.h"

EGHResult FGHProductionService::PerformWork(uint64 JobId, AGHPlanetCharacter& Worker)
{
    auto* Board = FGHWorkBoard::Find(Worker.GetWorld());
    if (!Board) return EGHResult::Stale;
    const auto Work = Board->TryClaim(JobId, Worker);
    if (!Work) return EGHResult::Stale;
    if (!Board->TryOccupy(Work->Claim))
        return Board->IsApproaching(Work->Ticket) ? EGHResult::Busy : EGHResult::Stale;
    return ExecuteWork(Work->Ticket, Work->Snapshot, Work->Claim);
}

EGHResult FGHProductionService::ExecuteWork(const FWorkTicket& Ticket, const FWorkSnapshot& Snapshot,
    const FWorkClaim& Claim)
{
    auto* Session = Ticket.Employer.BoundSession();
    auto* Board = Session ? FGHWorkBoard::Find(Session->GetWorld()) : nullptr;
    if (!Board) return EGHResult::Stale;

    // 先匹配完整凭据和回执。只有新提交需要访问工人、设施与当前工单。
    return Board->Submit(Ticket, Snapshot, Claim, [&]{ return ProcessWork(*Board, Ticket, Snapshot); });
}

EGHResult FGHProductionService::ProcessWork(FGHWorkBoard& Board, const FWorkTicket& Ticket, const FWorkSnapshot& Snapshot)
{
    using namespace GH::Journey;
    using R = EGHResult;

    auto& Session = *Ticket.Employer.Session.Get();
    auto& Worker = *Ticket.Worker.Get();
    auto& Station = *Ticket.Station.Get();
    const auto& J = Session.State();
    auto* World = Session.GetWorld();
    const auto* State = World->GetGameState<AGHGalaxyGameState>();
    const auto* Player = Ticket.Employer.Player();
    auto* Inventory = Player ? UGHInventoryComponent::ForPlayer(*Player) : nullptr;
    if (!State || !Inventory) return R::Stale;
    const auto& Current = Inventory->GetSnapshot();
    if (!GH::Players::TransactionMatches({Ticket.Action, Snapshot.Journal, Snapshot.Inventory, Snapshot.Layout}, J, &Current))
        return R::Stale;
    FSelection Selection;
    if (Ticket.Action == EGHAction::StartRecipe)
    {
        Selection = SelectDefinition(*State, Ticket.Action, Ticket.DefinitionId, Snapshot.CatalogVersion);
        if (Selection.Result != R::Success) return Selection.Result;
        if (GH::Offers::QuoteVersion(Ticket.Action, World, Selection.Version) != Snapshot.PriceVersion) return R::Stale;
    }
    const auto Result = CommitOrder({Worker, Ticket.Employer, *Inventory}, Ticket.PlaceId, Ticket.Action, Selection.Line,
        Snapshot, [&](const AGHFieldStation& Selected)
        {
            return &Selected == &Station && Board.IsExecuting(Ticket);
        });
    if (Result == R::Success && Ticket.Employer.BoundSession())
    {
        // 库存提交可能触发同步回调，手势不能落到重生后的工人身上。
        if (Ticket.Worker.IsValid() && !Worker.GetController() && FGHActionEpoch(Worker) == Ticket.WorkerEpoch && Ticket.Station.IsValid())
            GH::Action::ShowWorkGesture(Worker, Station, Ticket.Action);
        if (auto* Owner = Session.GetOwner(); IsValid(Owner))
        {
            auto* Employer = Ticket.Employer.Player();
            if (Ticket.bDispatched && Employer && Ticket.Station.IsValid())
                GH::Action::ShowWorkGesture(*Employer, Station, Ticket.Action);
            Owner->ForceNetUpdate();
        }
    }
    return Result;
}
