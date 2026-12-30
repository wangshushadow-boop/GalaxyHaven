#include "Facility/GHFieldStation.h"
#include "Debug/GHDebug.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "GameFramework/Pawn.h"
#include "Planet/GHPlanetCatalog.h"

// 公共实体常驻本星，随区域开关显示。私人设施只由各自的工位引用。
void AGHFieldStation::RegisterStation(AGameStateBase* State)
{
    if (auto* Game = Cast<AGHGalaxyGameState>(State))
        Game->Planet().Stations.Add(SiteId, this);
}

AGHFieldStation* AGHFieldStation::StationAt(const UWorld& World, EGHStationSite Site)
{
    const auto* Game = World.GetGameState<AGHGalaxyGameState>();
    return Game ? Game->Planet().Stations.FindRef(Site).Get() : nullptr;
}

bool AGHFieldStation::Prepare(UWorld& World)
{
    auto* Game = World.GetGameState<AGHGalaxyGameState>();
    if (!Game || World.GetNetMode() != NM_DedicatedServer) return false;
    const auto& Planet = Game->Planet();
    const auto Terrain = Planet.Terrain();
    if (!Terrain) return false;
    const auto& Sites = Terrain->Landmarks();
    const auto Place = [&](EGHStationSite Site, FVector FootM)
    {
        if (StationAt(World, Site)) return true;
        if (FootM.IsNearlyZero() || FootM.ContainsNaN()) return false;
        const FTransform Pose(FRotationMatrix::MakeFromZY(FootM, FootM - Sites.Plateau).ToQuat(),
            Planet.Frame().ToWorld(FootM));
        auto* Station = World.SpawnActorDeferred<AGHFieldStation>(StaticClass(), Pose);
        if (!Station) return false;
        Station->SiteId = Site;
        if (Site == EGHStationSite::Service)
        {
            const FGuid Seed = FGuid::NewGuid();
            Station->SessionSeed = (uint64(Seed.A) << 32) | Seed.B;
        }
        Station->FinishSpawning(Pose);
        if (!IsValid(Station)) return false;
        if (!Station->HasActorBegunPlay()) Station->RegisterStation(Game);
        return true;
    };
    return Place(EGHStationSite::Service, Sites.Service) && Place(EGHStationSite::Port, Sites.Port) &&
        (GH::Planet::Role(World) != EGHPlanetRole::Resource || Place(EGHStationSite::Training, Sites.Training));
}

bool AGHFieldStation::Ready(UWorld& World)
{
    const auto* Service = StationAt(World, EGHStationSite::Service);
    const auto* Port = StationAt(World, EGHStationSite::Port);
    return Service && Service->IsAreaActive() && Port && Port->IsAreaActive();
}

double AGHFieldStation::ReachCm() const
{
    const double Limit = GH::Debug::Read(GetWorld(), EGHParam::CampReach);
    if (SiteId == EGHStationSite::Port) return FMath::Min(250., Limit);
    if (SiteId == EGHStationSite::Private || GH::Planet::Role(*GetWorld()) == EGHPlanetRole::TestHome) return Limit;
    return FMath::Min(500., Limit);
}

bool AGHFieldStation::InRange(const APawn& Player) const
{
    return IsAreaActive() && GetWorld() == Player.GetWorld() &&
        FVector::DistSquared(GetActorLocation(), Player.GetActorLocation()) <= FMath::Square(ReachCm());
}

bool AGHFieldStation::AtPort(const APawn& Player)
{
    const auto* Port = StationAt(*Player.GetWorld(), EGHStationSite::Port);
    return Port && Port->InReach(Player);
}

bool AGHFieldStation::AtTraining(const APawn& Player)
{
    const auto& World = *Player.GetWorld();
    const auto Role = GH::Planet::Role(World);
    if (Role == EGHPlanetRole::Hub || GH::Planet::Protected(World, Player.GetActorLocation())) return false;
    const auto* Site = StationAt(World, Role == EGHPlanetRole::Resource ? EGHStationSite::Training : EGHStationSite::Service);
    return Site && Site->InReach(Player);
}

AGHFieldStation* AGHFieldStation::Nearby(const APawn& Player)
{
    // 会话始终关联本星公共站。训练场只开放召唤，不改变工位或柜台的交互位置。
    auto* Service = StationAt(*Player.GetWorld(), EGHStationSite::Service);
    return Service && (Service->InReach(Player) || AtTraining(Player)) ? Service : nullptr;
}
