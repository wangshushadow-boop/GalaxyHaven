#include "Galaxy/GHTransit.h"
#include "Planet/GHPlanetCatalog.h"
#include "Quest/GHQuestCatalog.h"
#include "Galaxy/GHGalaxyHost.h"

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
    case EGHRoute::Shuttle: return Catalog->CanFly(Origin, Destination) ? ShuttleQuote(Quantity) : FQuote{};
    case EGHRoute::Ship: return ShipQuote(Quantity, Legs);
    case EGHRoute::Gate: return (From->Role == EGHPlanetRole::Home) != (To->Role == EGHPlanetRole::Home) ?
        GateQuote(Quantity) : FQuote{};
    case EGHRoute::Freight: return Quests::FreightStop(Origin) && Quests::FreightStop(Destination) ?
        FreightQuote(Quantity, Legs) : FQuote{};
    default: return {};
    }
}

GH::Transit::FQuote FGHGalaxyHost::CheckFlight(int32 Id, const FString& From, const FString& To,
    const FGHFlightPlan& Plan, const FGHJournal& Journal)
{
    using namespace GH::Transit;
    const auto& Ship = Journal.Ship;
    const auto* Catalog = GetDefault<UGHPlanetCatalog>();
    const auto* Start = Catalog->Find(Entry);
    if (!Start || Plan.Quantity != Ship.Quantity || Plan.Material != Ship.Material ||
        FailedHomes.Contains(To) || !Homes.CanEnter(Id, To) ||
        FailedHomes.Contains(From) || !Homes.CanEnter(Id, From)) return {};
    const auto* Source = Homes.Find(From);
    const auto* Target = Homes.Find(To);
    if ((Source ? Source->Revision : 0) != Plan.FromRevision ||
        (Target ? Target->Revision : 0) != Plan.ToRevision) return {};
    const bool bTest = Start->Role == EGHPlanetRole::TestHome;
    if (Plan.Route == EGHRoute::Shuttle)
        return Catalog->CanFly(From, To, bTest) ? ShuttleQuote(Ship.Quantity) : FQuote{};
    if (bTest || (Plan.Route != EGHRoute::Ship && Plan.Route != EGHRoute::Gate) || !Journal.CanAdvance()) return {};
    if (Plan.Route == EGHRoute::Gate && !(Source && Source->Gate == To) && !(Target && Target->Gate == From))
        return {};
    const auto Cost = Quote(Plan.Route, From, To, Ship.Quantity);
    if ((Cost.Fuel && (!Ship.bOwned || Ship.Fuel < Cost.Fuel)) || Journal.Wallet.Balance < Cost.Coins) return {};
    return Cost;
}
