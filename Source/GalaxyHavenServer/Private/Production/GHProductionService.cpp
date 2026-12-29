#include "Production/GHProductionService.h"
#include "Facility/GHFieldStation.h"
#include "Facility/GHMillPlacement.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Inventory/GHInventoryComponent.h"
#include "Players/GHPlayerTransactions.h"
#include "Planet/GHPlanetCharacter.h"
#include "Players/GHPlayerSession.h"
#include "Production/GHProductionPlans.h"

AGHFieldStation* FGHProductionService::SelectOrderStation(const FGHJournal& Journal, EGHAction Action)
{
    // 营地工单仍在营地领取。失厂时保留工单的设施编号，改在营地取件或退料。
    if (Action == EGHAction::Collect)
        return Journal.Order.FacilityId && Journal.Mill ? Journal.Mill.Get() : Journal.Camp.Get();
    if (Action == EGHAction::StartRecipe)
        return IsValid(Journal.Mill) ? Journal.Mill.Get() : Journal.Camp.Get();
    return nullptr;
}

EGHResult FGHProductionService::CheckOrderAccess(const AGHPlanetCharacter& Actor, const AGHFieldStation* Station,
    const UGHPlayerSession& Session, int32 OrderId, EGHOrder Stage)
{
    if (!IsValid(Station)) return EGHResult::TooFar;
    const auto Access = Station->CheckWorkAccess(Actor);
    if (Access != EGHResult::Success) return Access;
    const auto& Order = Session.State().Order;
    if (!Station->Serves(Session) || OrderId != Order.Id || Stage != Order.Stage) return EGHResult::Stale;
    return EGHResult::Success;
}

EGHResult FGHProductionService::CommitOrder(UGHPlayerSession& Session, UGHInventoryComponent& Inventory,
    const AGHFieldStation& Station, EGHAction Action, const FGHOffer* Recipe,
    int32 ExpectedInventory, int32 ExpectedLayout)
{
    using R = EGHResult;
    const auto& J = Session.State();
    auto Bag = Inventory.GetSnapshot();
    auto Order = J.Order;
    if (Action == EGHAction::StartRecipe)
    {
        if (Order.Id == MAX_int32) return R::Busy;
        const auto Status = GH::Production::StartOrder(Recipe, Station.FacilityId, Bag, Order, Session.GetWorld());
        if (Status != R::Success) return Status;
        ++Order.Id;
    }
    else if (Action == EGHAction::Collect)
    {
        // 成品和失厂退料都只读开工快照。满包拒绝时整单保留。
        const auto Status = GH::Production::CollectOrder(Order, Bag);
        if (Status != R::Success) return Status;
    }
    else return R::Invalid;

    // 玩家与工人竞争同一份库存。装备回调只能看到工单与库存都已提交的状态。
    return Inventory.CommitSnapshot(MoveTemp(Bag), ExpectedInventory, ExpectedLayout, [&]
    {
        Session.CommitOrder(MoveTemp(Order));
    }, Action == EGHAction::Collect ? GH::Inventory::EGrant::Delivery : GH::Inventory::EGrant::Materials)
        ? R::Success : R::Stale;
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
        const auto* Station = SelectOrderStation(J, Intent.Action);
        const auto Access = CheckOrderAccess(C.Player, Station, Session, Intent.OrderId, Intent.OrderStage);
        if (Access != R::Success) return Access;
        return CommitOrder(Session, *Inventory, *Station, Intent.Action, C.Selection.Line, Intent.Inventory, Intent.Layout);
    }

    if (J.Mill) return R::Already;
    if (!GH::Production::CanStartOrder(J.Order.Stage)) return R::Busy;
    if (Intent.Building != C.State.Structures().Revision()) return R::Stale;
    GH::Facility::FMillSite Site;
    const auto Status = GH::Facility::SelectMillSite(C.Player, C.State, Site);
    if (Status != R::Success) return Status;
    auto Bag = Inventory->GetSnapshot();
    auto* World = Session.GetWorld();
    const auto Payment = GH::Production::Recipe(C.Selection.Line, Bag, World);
    if (Payment != R::Success) return Payment;

    auto* Mill = World->SpawnActor<AGHFieldStation>(Site.Transform.GetLocation(), Site.Transform.Rotator());
    if (!IsValid(Mill)) return R::Blocked;
    Mill->SetMillFloor(Session, Site.FloorId, Intent.DefinitionId, MoveTemp(Site.Supports));
    if (!Inventory->CommitSnapshot(MoveTemp(Bag), Intent.Inventory, Intent.Layout, [&]
    {
        Session.InstallMill(*Mill);
    }))
    {
        Mill->Destroy();
        return R::Stale;
    }
    return R::Success;
}
