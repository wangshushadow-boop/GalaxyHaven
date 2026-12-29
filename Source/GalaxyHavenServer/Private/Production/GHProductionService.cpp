#include "Production/GHProductionService.h"
#include "Facility/GHFieldStation.h"
#include "Data/GHOfferCatalog.h"
#include "Facility/GHMillPlacement.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Inventory/GHInventoryPlacement.h"
#include "Players/GHPlayerTransactions.h"
#include "Players/GHInventoryReservations.h"
#include "Planet/GHPlanetCharacter.h"
#include "Players/GHPlayerSession.h"
#include "Production/GHProductionPlans.h"

EGHResult FGHProductionService::CheckOrderAccess(const GH::Interaction::FOption& Option,
    const UGHPlayerSession& Session, int32 PlaceId, int32 OrderId, EGHOrder Stage)
{
    const auto* Place = Session.State().Production.Find(PlaceId);
    if (!Place || OrderId != Place->Order.Id || Stage != Place->Order.Stage) return EGHResult::Stale;
    if (!Option.Available()) return Option.Status();
    const auto* Station = Option.Selected<AGHFieldStation>();
    return Station && Station->Serves(Session) ? EGHResult::Success : EGHResult::Stale;
}

EGHResult FGHProductionService::CommitOrder(UGHPlayerSession& Session, UGHInventoryComponent& Inventory,
    const AGHFieldStation& Station, int32 PlaceId, EGHAction Action, const FGHOffer* Recipe,
    int32 ExpectedInventory, int32 ExpectedLayout)
{
    using R = EGHResult;
    const auto& J = Session.State();
    auto Bag = Inventory.GetSnapshot();
    const auto* Place = J.Production.Find(PlaceId);
    if (!Place) return R::Stale;
    auto Candidate = *Place;
    auto& Order = Candidate.Order;
    const auto Status = GH::Production::PlanOrder(Action, Recipe, Station.FacilityId, Bag, Order, Session.GetWorld());
    if (Status != R::Success) return Status;
    const auto Pending = GH::Players::PendingGrants(J, &Candidate);

    // 玩家与工人竞争同一份库存。装备回调只能看到工单与库存都已提交的状态。
    return Inventory.CommitSnapshot(MoveTemp(Bag), ExpectedInventory, ExpectedLayout, [&]
    {
        Session.CommitOrder(PlaceId, MoveTemp(Order));
    }, Action == EGHAction::Collect ? GH::Inventory::EGrant::Delivery : GH::Inventory::EGrant::Materials, &Pending);
}

EGHResult FGHProductionService::Execute(UGHPlayerSession& Session, const GH::Journey::Server::FContext& C)
{
    using R = EGHResult;
    auto* Inventory = Session.GetOwner()->FindComponentByClass<UGHInventoryComponent>();
    if (!Inventory) return R::Invalid;
    const auto Checked = GH::Players::CheckTransaction(C, &Inventory->GetSnapshot(), false);
    if (Checked != R::Success) return Checked;

    const auto& Intent = C.Intent;
    const auto& J = Session.State();
    if (Intent.Action != EGHAction::BuildMill)
    {
        const auto Option = GH::Production::WorkOption(&C.Player, J, Intent.Action,
            C.Selection.Line ? C.Selection.Line->FacilityId : 0, Intent.PlaceId);
        const auto Access = CheckOrderAccess(Option, Session, Intent.PlaceId, Intent.OrderId, Intent.OrderStage);
        if (Access != R::Success) return Access;
        return CommitOrder(Session, *Inventory, *Option.Selected<AGHFieldStation>(), Intent.PlaceId, Intent.Action,
            C.Selection.Line, Intent.Inventory, Intent.Layout);
    }

    if (Intent.PlaceId || Intent.OrderId || Intent.OrderStage != EGHOrder::Idle) return R::Invalid;
    if (Intent.Building != C.State.Planet().Structures().Revision()) return R::Stale;
    const int32 Revision = J.Revision;
    FGHInventoryPlacement Plan(*Inventory);
    GH::Facility::FMillSite Site;
    const auto Status = GH::Facility::SelectMillSite(C.Player, C.State, Site);
    if (Status != R::Success) return Status;
    const auto Payment = GH::Production::Recipe(C.Selection.Line, Plan.Next, Session.GetWorld());
    if (Payment != R::Success) return Payment;
    return Plan.Commit<AGHFieldStation>(C.Player, Site.Transform, [&]
    {
        return Session.IsBound() && J.Revision == Revision &&
            Intent.Building == C.State.Planet().Structures().Revision();
    }, [&](AGHFieldStation& Mill)
    {
        Mill.SetMillFloor(Session, Site.FloorId, Intent.DefinitionId, MoveTemp(Site.Supports));
        Session.InstallMill(Mill);
    });
}
