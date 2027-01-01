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

const AGHPlanetCharacter* AGHInventoryPlayerController::ResolveOperator(const FGHActorAuthority& Authority) const
{
    const auto* Walker = Authority.Player();
    if (!Walker || Authority.Session.Get() != Session.Get() || bWriteFailed || Walker->Health() <= 0) return nullptr;
    const auto* Travel = FindComponentByClass<UGHPlanetTravel>();
    return Travel && !Travel->IsBoarding() ? Walker : nullptr;
}

bool AGHInventoryPlayerController::AtService(const FGHActorAuthority& Authority) const
{
    const auto* Walker = ResolveOperator(Authority);
    if (!Walker) return false;
    const auto* Station = AGHFieldStation::StationAt(*GetWorld(), EGHStationSite::Service);
    return IsValid(Station) && Station == Session->State().Camp.Get() && Station->InReach(*Walker);
}

// 刷新服务站只读面板不要求资产版本和动作空闲。
bool AGHInventoryPlayerController::CanCommitService(const FGHActorAuthority& Authority, FGHAssetVersion Expected) const
{
    const auto* Walker = ResolveOperator(Authority);
    return Walker && Expected == AssetVersion() && Walker->Actions().Allows(EGHMotion::Interact);
}
