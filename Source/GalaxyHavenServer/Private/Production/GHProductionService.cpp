#include "Production/GHProductionService.h"
#include "AI/GHWorkBoard.h"
#include "Facility/GHFieldStation.h"
#include "Home/GHHome.h"
#include "Data/GHOfferCatalog.h"
#include "Facility/GHMillPlacement.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Inventory/GHInventoryPlacement.h"
#include "Action/GHPlayerTransactions.h"
#include "Planet/GHPlanetCharacter.h"
#include "Planet/GHPlanetCatalog.h"
#include "Players/GHPlayerSession.h"
#include "Production/GHProductionPlans.h"

EGHResult FGHProductionService::CommitOrder(UGHPlayerSession& Session, UGHInventoryComponent& Inventory,
    AGHPlanetCharacter& Actor, int32 PlaceId, EGHAction Action, const FGHOffer* Recipe,
    const FWorkSnapshot& Expected, TFunctionRef<bool(const AGHFieldStation&)> Authorized)
{
    using R = EGHResult;
    const auto& J = Session.State();
    const auto CurrentPlace = [&]()
    {
        const auto* Place = J.Production.Find(PlaceId);
        return Place && Expected.OrderId == Place->Order.Id && Expected.OrderStage == Place->Order.Stage ? Place : nullptr;
    };
    const auto* Place = CurrentPlace();
    if (!Place) return R::Stale;
    if (!GH::Home::Allowed(*Session.GetOwner(), EGHHomeRight::Manage)) return R::Blocked;
    // 撤星后主星只代领本人的成品或退料，不能借失厂工位开新单。
    if (PlaceId && !GH::Planet::CanBuild(*Actor.GetWorld()) &&
        !(GH::Planet::Role(*Actor.GetWorld()) == EGHPlanetRole::Hub && Place->bLost &&
          Action == EGHAction::Collect && GH::Production::CanCollectOrder(Place->Order.Stage))) return R::Blocked;
    const auto Option = GH::Production::WorkOption(&Actor, J, Action, Recipe ? Recipe->FacilityId : 0, PlaceId);
    if (!Option.Available()) return Option.Status();
    const auto* Station = Option.Selected<AGHFieldStation>();
    // 视线查询可能同步加载场景。重新取工位并按发起来源复核授权，不能沿用回调前的对象。
    Place = CurrentPlace();
    const auto Current = [&]{ return IsValid(Station) && Station->Serves(Session) && Authorized(*Station); };
    if (!Place || !Current() ||
        !GH::Players::TransactionMatches({Action, Expected.Journal, Expected.Inventory, Expected.Layout}, J,
            &Inventory.GetSnapshot())) return R::Stale;
    auto Bag = Inventory.GetSnapshot();
    auto Candidate = *Place;
    auto& Order = Candidate.Order;
    const auto Status = GH::Production::PlanOrder(Action, Recipe, Station->FacilityId, Bag, Order, Session.GetWorld());
    if (Status != R::Success) return Status;
    const auto Pending = J.PendingGrants(&Candidate);

    // 玩家与工人竞争同一份库存。装备回调只能看到工单与库存都已提交的状态。
    return Inventory.CommitSnapshot(MoveTemp(Bag), Expected.Inventory, Expected.Layout, [&]
    {
        Session.CommitOrder(PlaceId, MoveTemp(Order));
    }, Action == EGHAction::Collect ? GH::Inventory::EGrant::Delivery : GH::Inventory::EGrant::Materials, &Pending, Current);
}

EGHResult FGHProductionService::Execute(UGHPlayerSession& Session, const GH::Journey::Server::FContext& C)
{
    using R = EGHResult;
    auto* Inventory = UGHInventoryComponent::ForPlayer(C.Player);
    if (!Inventory || Inventory->GetOwner() != Session.GetOwner()) return R::Invalid;
    const auto Checked = GH::Players::CheckTransaction(C, &Inventory->GetSnapshot(), false);
    if (Checked != R::Success) return Checked;

    const auto& Intent = C.Intent;
    const auto& J = Session.State();
    if (Intent.Action != EGHAction::BuildMill)
        return CommitOrder(Session, *Inventory, C.Player, Intent.PlaceId, Intent.Action, C.Selection.Line,
            {Intent.Journal, Intent.Inventory, Intent.Layout, Intent.OrderId, Intent.OrderStage},
            [&](const AGHFieldStation&)
            {
                return GH::Home::AuthorizedPlayer(C.Authority, EGHHomeRight::Manage) == &C.Player &&
                    UGHInventoryComponent::ForPlayer(C.Player) == Inventory;
            });

    if (!GH::Home::Allowed(*Session.GetOwner(), EGHHomeRight::Manage)) return R::Blocked;
    if (Intent.PlaceId || Intent.OrderId || Intent.OrderStage != EGHOrder::Idle) return R::Invalid;
    if (Intent.Building != C.State.Planet().Structures().Revision()) return R::Stale;
    const int32 Revision = J.Revision;
    FGHInventoryPlacement Plan(*Inventory, C.Authority);
    GH::Facility::FMillSite Site;
    const auto Status = GH::Facility::SelectMillSite(C.Player, C.State, Site);
    if (Status != R::Success) return Status;
    const auto Payment = GH::Production::Recipe(C.Selection.Line, Plan.Next, Session.GetWorld());
    if (Payment != R::Success) return Payment;
    return Plan.Commit<AGHFieldStation>(C.Player, Site.Transform, EGHHomeRight::Manage, [&]
    {
        return J.Revision == Revision && Intent.Building == C.State.Planet().Structures().Revision();
    }, [&](AGHFieldStation& Mill)
    {
        Mill.SetMillFloor(Session, Site.FloorId, Intent.DefinitionId, MoveTemp(Site.Supports));
        Session.InstallMill(Mill);
    });
}
