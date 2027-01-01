#include "Galaxy/GHInventoryGameMode.h"
#include "Facility/GHFieldStation.h"
#include "Galaxy/GHPlanetTravel.h"
#include "Planet/GHPlanetCharacter.h"

FGHAssetVersion::FGHAssetVersion(const FGHJournal& Log, const FGHInventorySnapshot& Bag)
    : Journal(Log.Revision), Inventory(Bag.Revision), Layout(Bag.Layout.Version)
{
}

FGHAssetVersion AGHInventoryPlayerController::AssetVersion() const
{
    return {Session->State(), Inventory->GetSnapshot()};
}

const AGHPlanetCharacter* AGHInventoryPlayerController::ResolveOperator(const FGHActorIntent& Actor) const
{
    const auto* Walker = Actor.Resolve(this);
    const auto* Travel = FindComponentByClass<UGHPlanetTravel>();
    return Session->IsBound() && !bWriteFailed && Travel && !Travel->IsBoarding() &&
        Walker && Walker->Health() > 0 ? Walker : nullptr;
}

bool AGHInventoryPlayerController::AtService(const FGHActorIntent& Actor) const
{
    const auto* Walker = ResolveOperator(Actor);
    if (!Walker) return false;
    const auto* Station = AGHFieldStation::StationAt(*GetWorld(), EGHStationSite::Service);
    return IsValid(Station) && Station == Session->State().Camp.Get() && Station->InReach(*Walker);
}

// 刷新服务站只读面板不要求资产版本和动作空闲。
bool AGHInventoryPlayerController::CanCommitService(const FGHActorIntent& Actor, FGHAssetVersion Expected) const
{
    const auto* Walker = Actor.Resolve(this);
    return Walker && Expected == AssetVersion() && Walker->Actions().Allows(EGHMotion::Interact);
}
