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

bool AGHInventoryPlayerController::AtService() const
{
    const auto* Walker = GetPawn<AGHPlanetCharacter>();
    const auto* Travel = FindComponentByClass<UGHPlanetTravel>();
    if (!Session->IsBound() || bWriteFailed || !Travel || Travel->IsBoarding() ||
        !IsValid(Walker) || Walker->GetController() != this || Walker->Health() <= 0) return false;
    const auto* Station = AGHFieldStation::StationAt(*GetWorld(), EGHStationSite::Service);
    return IsValid(Station) && Station == Session->State().Camp.Get() && Station->InReach(*Walker);
}

// 刷新服务站只读面板不要求资产版本和动作空闲。
bool AGHInventoryPlayerController::CanCommitService(FGHAssetVersion Expected) const
{
    const auto* Walker = GetPawn<AGHPlanetCharacter>();
    return Expected == AssetVersion() && IsValid(Walker) && !Walker->Ranged().DrawingBow() &&
        Walker->Actions().Allows(EGHMotion::Interact);
}
