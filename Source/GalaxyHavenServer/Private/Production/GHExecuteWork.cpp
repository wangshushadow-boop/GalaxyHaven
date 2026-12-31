#include "Production/GHProductionService.h"
#include "Action/GHMotionCommands.h"
#include "Data/GHOfferCatalog.h"
#include "Facility/GHFieldStation.h"
#include "Home/GHHome.h"
#include "Production/GHProductionPlans.h"
#include "Players/GHPlayerSession.h"
#include "AI/GHWorkApproach.h"
#include "Engine/World.h"
#include "GameFramework/Controller.h"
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

// 农工在线时可以代办主人的公共工单。作业期间才生成实体，生产时钟和交付仍归原工单。
EGHResult FGHProductionService::StartWithWorker(UGHPlayerSession& Session, const GH::Journey::Server::FContext& C)
{
    using R = EGHResult;
    auto* Board = FindWorkBoard(Session.GetWorld());
    auto* Station = C.Journal.Camp.Get();
    const auto& Intent = C.Intent;
    const auto Binding = Session.BindingId();
    if (!Board || !IsValid(Station) || !Station->InReach(C.Player) ||
        !GH::Home::Allowed(C.Player, EGHHomeRight::Manage)) return R::Blocked;
    const auto& Order = C.Journal.Production.Places[0].Order;
    if (Order.Id != Intent.OrderId || Order.Stage != Intent.OrderStage) return R::Stale;
    if (!GH::Production::CanStartOrder(Order)) return R::Busy;
    auto* Journey = Session.GetOwner()->FindComponentByClass<UGHJourney>();
    if (!Journey || Journey->HasPendingWork()) return R::Busy;
    auto* Worker = FGHWorkSlots::SpawnWorker(*Station);
    if (!IsValid(Worker)) return R::NotReady;

    // 生成角色会触发场景回调。保留发起时的授权、工单和报价，抵达后只能按这一笔请求提交。
    const auto* Inventory = UGHInventoryComponent::ForPlayer(C.Player);
    auto Checked = Inventory && IsValid(Station) && C.Journal.Camp == Station ?
        GH::Players::CheckTransaction(C, &Inventory->GetSnapshot(), true) : R::Stale;
    if (Checked == R::Success && (!IsValid(Worker) || !IsValid(Journey) || Session.BindingId() != Binding ||
        !Intent.Motion.Matches(C.Player) || C.Player.GetController() != Session.GetOwner() ||
        C.Journal.Camp != Station)) Checked = R::Stale;
    if (Checked == R::Success)
    {
        const FWorkSnapshot Expected{Intent.Journal, Intent.Inventory, Intent.Layout, Intent.OrderId,
            Intent.OrderStage, Intent.CatalogVersion, Intent.PriceVersion};
        const auto Ticket = Board->Authorize(Session, *Worker, *Station, Intent.Action, Intent.DefinitionId, 30., 0, &Expected);
        if (Ticket && UGHWorkApproach::Start(*Ticket, *Journey, Intent)) return R::Busy;
        if (Ticket) Board->Revoke(Session, Ticket->JobId);
    }
    if (IsValid(Worker) && !Worker->GetController()) Worker->Destroy();
    return Checked == R::Success ? R::Blocked : Checked;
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
    const auto Result = ProcessWork(*Board, Ticket, Snapshot);
    Board->FinishSubmission(Ticket.JobId, Result);
    return Result;
}

EGHResult FGHProductionService::ProcessWork(FGHWorkBoard& Board, const FWorkTicket& Ticket, const FWorkSnapshot& Snapshot)
{
    using namespace GH::Journey;
    using namespace GH::Journey::Server;
    using R = EGHResult;

    auto& Session = *Ticket.Session.Get();
    auto& Worker = *Ticket.Worker.Get();
    auto& Station = *Ticket.Station.Get();
    const auto& J = Session.State();
    auto* World = Session.GetWorld();
    const auto* State = World->GetGameState<AGHGalaxyGameState>();
    auto* Inventory = UGHInventoryComponent::ForPlayer(*Ticket.Employer.Get());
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
    const auto Result = CommitOrder(Session, *Inventory, Worker, Ticket.PlaceId, Ticket.Action, Selection.Line,
        Snapshot, [&](const AGHFieldStation& Selected) { return &Selected == &Station && Board.IsAuthorized(Ticket); });
    if (Result == R::Success && Ticket.Session.IsValid() && Session.BindingId() == Ticket.Binding)
    {
        // 库存提交可能触发同步回调，手势不能落到重生后的工人身上。
        if (Ticket.Worker.IsValid() && Worker.Actions().Life() == Ticket.WorkerLife && Ticket.Station.IsValid())
            GH::Action::ShowWorkGesture(Worker, Station, Ticket.Action);
        if (auto* Owner = Session.GetOwner(); IsValid(Owner))
        {
            auto* Employer = Ticket.Employer.Get();
            if (Ticket.bDispatched && Employer && Employer->MatchesControl(Ticket.EmployerControl) &&
                Employer->Actions().Life() == Ticket.EmployerLife &&
                Employer->GetController() == Owner && Ticket.Station.IsValid())
                GH::Action::ShowWorkGesture(*Employer, Station, Ticket.Action);
            Owner->ForceNetUpdate();
        }
    }
    return Result;
}
