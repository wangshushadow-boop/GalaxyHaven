#include "Facility/GHHubStaff.h"
#include "Facility/GHFieldStation.h"
#include "Planet/GHPlanetCatalog.h"
#include "GameFramework/Pawn.h"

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

const FGHAttendant* FGHAttendant::Nearest(TConstArrayView<FGHAttendant> Staff, FVector LocalPosition)
{
    const FGHAttendant* Selected = nullptr;
    double Best = FMath::Square(145.);
    for (const auto& Person : Staff)
    {
        const double D = FVector::DistSquared(LocalPosition, Person.At(95.));
        if (D < Best || (D == Best && (!Selected || Person.Id < Selected->Id)))
        {
            Best = D;
            Selected = &Person;
        }
    }
    return Selected;
}

const FGHAttendant* UGHHubStaff::TalkTarget(const APawn& Actor)
{
    const auto* World = Actor.GetWorld();
    if (!World || GH::Planet::Role(*World) != EGHPlanetRole::Hub) return nullptr;
    for (auto Site : {EGHStationSite::Service, EGHStationSite::Port})
    {
        const auto* Station = AGHFieldStation::StationAt(*World, Site);
        if (!Station) continue;
        const auto Local = Station->GetActorTransform().InverseTransformPosition(Actor.GetActorLocation());
        // 对话距离只缩小选择范围。所有服务仍按所在站点的半径、区域和视线判断。
        if (const auto* Person = FGHAttendant::Nearest(At(*Station), Local))
            return Station->InReach(Actor) ? Person : nullptr;
    }
    return nullptr;
}
