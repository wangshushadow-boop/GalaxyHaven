#include "Production/GHProductionService.h"
#include "Action/GHMotionCommands.h"
#include "Data/GHOfferCatalog.h"
#include "Facility/GHFieldStation.h"
#include "Players/GHPlayerSession.h"
#include "AI/GHWorkBoard.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Inventory/GHInventoryComponent.h"
#include "Players/GHPlayerTransactions.h"
#include "Planet/GHPlanetCharacter.h"

namespace
{
    FGHWorkBoard* FindWorkBoard(UWorld* World)
    {
        if (!World || World->GetNetMode() != NM_DedicatedServer) return nullptr;
        auto* Subsystem = World->GetSubsystem<UGHWorkSubsystem>();
        return Subsystem ? &Subsystem->Board() : nullptr;
    }
}

EGHResult FGHProductionService::PerformWork(uint64 JobId, AGHPlanetCharacter& Worker)
{
    auto* Board = FindWorkBoard(Worker.GetWorld());
    if (!Board) return EGHResult::Stale;
    const auto Work = Board->TryClaim(JobId, Worker);
    if (!Work) return EGHResult::Stale;
    if (!Board->TryOccupy(Work->Claim)) return EGHResult::Busy;
    return ExecuteWork(Work->Ticket, Work->Snapshot, Work->Claim);
}

EGHResult FGHProductionService::ExecuteWork(const FWorkTicket& Ticket, const FWorkSnapshot& Snapshot,
    const FWorkClaim& Claim)
{
    auto* Session = Ticket.Session.Get();
    auto* Board = Session ? FindWorkBoard(Session->GetWorld()) : nullptr;
    if (!Board) return EGHResult::Stale;

    // 先匹配完整凭据和回执。只有新提交需要访问工人、设施与当前工单。
    if (const auto Existing = Board->BeginSubmission(Ticket, Snapshot, Claim)) return *Existing;
    const auto Result = ProcessWork(*Session, Ticket, Snapshot);
    Board->FinishSubmission(Ticket.JobId, Result);
    return Result;
}

EGHResult FGHProductionService::ProcessWork(UGHPlayerSession& Session, const FWorkTicket& Ticket, const FWorkSnapshot& Snapshot)
{
    using namespace GH::Journey;
    using namespace GH::Journey::Server;
    using R = EGHResult;

    auto& Worker = *Ticket.Worker.Get();
    auto& Station = *Ticket.Station.Get();
    const auto& J = Session.State();
    auto* World = Session.GetWorld();
    const auto* State = World->GetGameState<AGHGalaxyGameState>();
    auto* Inventory = Session.GetOwner()->FindComponentByClass<UGHInventoryComponent>();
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
    const auto Option = GH::Production::WorkOption(&Worker, J, Ticket.Action,
        Selection.Line ? Selection.Line->FacilityId : 0, Ticket.PlaceId);
    const auto Access = CheckOrderAccess(Option, Session, Ticket.PlaceId, Snapshot.OrderId, Snapshot.OrderStage);
    if (Access != R::Success) return Access;
    if (Option.Selected<AGHFieldStation>() != &Station) return R::Stale;
    const auto Result = CommitOrder(Session, *Inventory, Station, Ticket.PlaceId, Ticket.Action, Selection.Line,
        Snapshot.Inventory, Snapshot.Layout);
    if (Result == R::Success && Ticket.Session.IsValid())
    {
        // 库存提交可能触发同步回调，手势不能落到重生后的工人身上。
        if (Ticket.Worker.IsValid() && Worker.Actions().Life() == Ticket.WorkerLife && Ticket.Station.IsValid())
            GH::Action::ShowWorkGesture(Worker, Station, Ticket.Action);
        if (auto* Owner = Session.GetOwner(); IsValid(Owner)) Owner->ForceNetUpdate();
    }
    return Result;
}
