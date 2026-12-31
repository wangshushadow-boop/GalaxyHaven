#include "Galaxy/GHTransit.h"
#include "Planet/GHPlanetCatalog.h"
#include "Inventory/GHInventoryComponent.h"
#include "Galaxy/GHGalaxyHost.h"
#include <gametools/economy/trade.hpp>

// 只统计随角色离星的实物，原星箱子、预留产出和站内待领货物不随行。
int32 GH::Transit::Payload(const FGHInventorySnapshot& Bag, const FGHJournal& Journal)
{
    const auto Materials = Bag.Layout.Materials();
    if (!Materials || !Journal.Ship.Valid(GH::Inventory::MaterialCount())) return INDEX_NONE;
    int64 Count = Journal.Ship.Quantity;
    for (const int32 Units : *Materials) Count += Units;
    for (const int32 Units : Bag.Stock) Count += Units;
    int64 Remainder = 0;
    for (const int32 Units : Bag.Fractions) Remainder += Units;
    Count += FMath::DivideAndRoundUp<int64>(Remainder, GH::Stock::UnitsPerItem);
    for (const auto& Entry : Journal.Quest.Entries) Count += Entry.FreightQuantity();
    return int32(FMath::Min<int64>(Count, MAX_int32));
}

GH::Transit::FQuote GH::Transit::Quote(EGHRoute Route, const FString& Origin, const FString& Destination, int32 Quantity)
{
    const auto* Catalog = GetDefault<UGHPlanetCatalog>();
    const auto* From = Catalog->Find(Origin);
    const auto* To = Catalog->Find(Destination);
    if (!From || !To || From == To || From->Role == EGHPlanetRole::TestHome || To->Role == EGHPlanetRole::TestHome)
        return {};
    const int32 Legs = From->Role == EGHPlanetRole::Hub || To->Role == EGHPlanetRole::Hub ? 1 : 2;
    switch (Route)
    {
    case EGHRoute::Shuttle:
        if (Catalog->CanFly(Origin, Destination)) return ShuttleQuote(Quantity);
        return Catalog->CanFly(Origin, Catalog->DefaultId) && Catalog->CanFly(Catalog->DefaultId, Destination) ?
            ShuttleQuote(Quantity, 2) : FQuote{};
    case EGHRoute::Ship: return ShipQuote(Quantity, Legs);
    case EGHRoute::Gate: return (From->Role == EGHPlanetRole::Home) != (To->Role == EGHPlanetRole::Home) ?
        GateQuote(Quantity) : FQuote{};
    case EGHRoute::Freight: return Catalog->IsFreightStop(Origin) && Catalog->IsFreightStop(Destination) ?
        FreightQuote(Quantity, Legs) : FQuote{};
    default: return {};
    }
}

FGHGalaxyHost::FFare FGHGalaxyHost::CheckFlight(int32 Id, const FString& From, const FString& To,
    const FGHFlightPlan& Plan, const FGHInventorySnapshot& Bag, const FGHJournal& Journal)
{
    using namespace GH::Transit;
    const auto& Ship = Journal.Ship;
    const auto* Catalog = GetDefault<UGHPlanetCatalog>();
    const auto* Start = Catalog->Find(Entry);
    if (!Start || Plan.Quantity < 0 || Plan.Quantity != Payload(Bag, Journal) || Plan.Material != Ship.Material ||
        !CanEnter(Id, To) || !CanEnter(Id, From)) return {};
    const auto* Source = Homes.Find(From);
    const auto* Target = Homes.Find(To);
    if ((Source ? Source->Revision : 0) != Plan.FromRevision ||
        (Target ? Target->Revision : 0) != Plan.ToRevision) return {};
    const bool bTest = Start->Role == EGHPlanetRole::TestHome;
    if (Plan.Route == EGHRoute::Shuttle)
        return {Catalog->CanFly(From, To, bTest) ? ShuttleQuote(Plan.Quantity) : FQuote{}};
    if (bTest || (Plan.Route != EGHRoute::Ship && Plan.Route != EGHRoute::Gate) || !Journal.CanAdvance()) return {};
    if (Plan.Route == EGHRoute::Gate && !(Source && Source->Gate == To) && !(Target && Target->Gate == From))
        return {};
    const auto Cost = Quote(Plan.Route, From, To, Plan.Quantity);
    if (!Cost.Valid() || (Cost.Fuel && !Ship.bOwned)) return {};
    const auto Paid = gametools::economy::plan_balances(Journal.Wallet.Balance, -Cost.Coins, Ship.Fuel, -Cost.Fuel);
    if (Paid.status != gametools::economy::TradeStatus::Success) return {};
    return {Cost, Paid.first_after, int32(Paid.second_after)};
}

void FGHGalaxyHost::FFare::Apply(FGHJournal& Journal) const
{
    if (!Fuel && !Coins) return;
    Journal.Ship.Fuel = FuelAfter;
    Journal.SettleBalance(BalanceAfter, Journal.Wallet.PlayedMs);
}
