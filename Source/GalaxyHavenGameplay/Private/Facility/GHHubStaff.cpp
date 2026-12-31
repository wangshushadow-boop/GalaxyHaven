#include "Facility/GHHubStaff.h"
#include "Facility/GHFieldStation.h"
#include "Planet/GHPlanetCatalog.h"

void UGHHubStaff::PostInitProperties()
{
    Super::PostInitProperties();
    if (!HasAnyFlags(RF_ClassDefaultObject)) return;

    TSet<int32> Ids;
    for (auto* Rows : {&Plaza, &Port})
    {
        const bool bPort = Rows == &Port;
        const auto Reach = AGHFieldStation::PublicReachCm(bPort ? EGHStationSite::Port : EGHStationSite::Service);
        TArray<FBox> Occupied{AGHFieldStation::LocalRegionBounds()};
        for (const auto& Row : *Rows)
        {
            const auto Box = Row.Bounds();
            if (Row.Id <= 0 || Ids.Contains(Row.Id) || Row.Service == EGHHubService::None ||
                (Row.Service == EGHHubService::Flights) != bPort || Row.Offset.ContainsNaN() ||
                Row.At(100.).Size() > Reach ||
                Occupied.ContainsByPredicate([&](const FBox& Other){ return Other.Intersect(Box); }))
            {
                UE_LOG(LogTemp, Error, TEXT("主星服务角色 %d 编号、站点或站位无效，停用本批服务角色"), Row.Id);
                Plaza.Reset();
                Port.Reset();
                return;
            }
            Occupied.Add(Box);
            Ids.Add(Row.Id);
        }
    }
}

TConstArrayView<FGHAttendant> UGHHubStaff::At(const AGHFieldStation& Station)
{
    if (GH::Planet::Role(*Station.GetWorld()) != EGHPlanetRole::Hub) return {};
    const auto* Staff = GetDefault<UGHHubStaff>();
    if (Station.Site() == EGHStationSite::Service) return Staff->Plaza;
    if (Station.Site() == EGHStationSite::Port) return Staff->Port;
    return {};
}
