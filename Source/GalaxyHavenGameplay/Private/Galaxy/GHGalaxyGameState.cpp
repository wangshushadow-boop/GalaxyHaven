#include "Galaxy/GHGalaxyGameState.h"
#include "Galaxy/GHGalaxySubsystem.h"
#include "Engine/World.h"
#include "Net/UnrealNetwork.h"

void AGHGalaxyGameState::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME(AGHGalaxyGameState, Chart);
}

void AGHGalaxyGameState::PublishChart()
{
    if (!HasAuthority())
    {
        return;
    }

    const auto* Galaxy = GetWorld()->GetSubsystem<UGHGalaxySubsystem>();
    const auto* Map = Galaxy ? Galaxy->GetPublicMap() : nullptr;
    Chart = {};
    if (!Map)
    {
        Chart.bFailed = true;
        return;
    }

    Chart.Seed = Map->Seed;
    const auto ToString = [](std::string_view Value)
    {
        if (Value.empty()) return FString();
        const FUTF8ToTCHAR Converted(Value.data(), static_cast<int32>(Value.size()));
        return FString(Converted.Length(), Converted.Get());
    };
    TMap<FString, int32> Indices;
    for (const auto& Source : Map->Planets)
    {
        if (Source.Kind == GH::Galaxy::EKind::Home)
        {
            continue;
        }
        FGHChartPlanet& Planet = Chart.Planets.AddDefaulted_GetRef();
        Planet.Id = UTF8_TO_TCHAR(Source.Id.c_str());
        Planet.Name = ToString(Source.Name);
        Planet.Arm = ToString(Source.Arm);
        Planet.Resources = ToString(Source.Resources);
        Planet.DiameterM = Source.DiameterM;
        Planet.Position = FVector2f(Source.X, Source.Y) / float(GH::Galaxy::DiskRadius);
        Indices.Add(Planet.Id, Chart.Planets.Num() - 1);
    }
    for (const auto& Link : Map->Routes)
    {
        if (Link.Access == GH::Galaxy::EAccess::Authorized)
        {
            continue;
        }
        auto& Destination = Chart.Planets[Indices.FindChecked(UTF8_TO_TCHAR(Link.To.c_str()))];
        Destination.Previous = Indices.FindChecked(UTF8_TO_TCHAR(Link.From.c_str()));
        Destination.bFree = Link.Access == GH::Galaxy::EAccess::Free;
    }
    ForceNetUpdate();
}
