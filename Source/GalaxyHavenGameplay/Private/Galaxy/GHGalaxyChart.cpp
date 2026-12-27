#include "Galaxy/GHGalaxyChart.h"
#include "Galaxy/GHGalaxySubsystem.h"
#include "Debug/GHDebug.h"
#include "Engine/World.h"
#include "Planet/GHHomeTerrain.h"

void FGHGalaxyChart::Generate(const UWorld& World)
{
    const auto* Galaxy = World.GetSubsystem<UGHGalaxySubsystem>();
    const auto* Map = Galaxy ? Galaxy->GetPublicMap() : nullptr;
    if (!Map)
    {
        bFailed = true;
        return;
    }

    Seed = Map->Seed;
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
        FGHChartPlanet& Planet = Planets.AddDefaulted_GetRef();
        Planet.Id = UTF8_TO_TCHAR(Source.Id.c_str());
        Planet.Name = ToString(Source.Name);
        Planet.Arm = ToString(Source.Arm);
        Planet.Resources = ToString(Source.Resources);
        Planet.DiameterM = Source.DiameterM;
        Planet.Position = FVector2f(Source.X, Source.Y) / float(GH::Galaxy::DiskRadius);
        Indices.Add(Planet.Id, Planets.Num() - 1);
    }
    for (const auto& Link : Map->Routes)
    {
        if (Link.Access == GH::Galaxy::EAccess::Authorized)
        {
            continue;
        }
        auto& Destination = Planets[Indices.FindChecked(UTF8_TO_TCHAR(Link.To.c_str()))];
        Destination.Previous = Indices.FindChecked(UTF8_TO_TCHAR(Link.From.c_str()));
        Destination.bFree = Link.Access == GH::Galaxy::EAccess::Free;
    }
    auto LocalMap = *Map;
    if (!GH::Galaxy::TryAddHome(LocalMap, 1))
    {
        bFailed = true;
        return;
    }
    const auto& SourceHome = LocalMap.Planets.back();
    Home.Id = UTF8_TO_TCHAR(SourceHome.Id.c_str());
    Home.Name = TEXT("共享星球");
    Home.Position = FVector2f(SourceHome.X, SourceHome.Y) / float(GH::Galaxy::DiskRadius);
    Home.DiameterM = GH::Defaults::NewDiameter;
    Home.Previous = Indices.FindChecked(TEXT("C"));
    TerrainSeed = SourceHome.TerrainSeed;
    if (const auto* Tuning = World.GetSubsystem<UGHDebugTuning>())
    {
        TerrainSeed = Tuning->Configured(EGHParam::NewSeed, TerrainSeed);
        Home.DiameterM = Tuning->Configured(EGHParam::NewDiameter, Home.DiameterM);
    }
    // 显式指定的测试世界优先。热改候选值不能触碰当前世界。
    if (GH::Debug::Enabled())
    {
        uint32 OverrideSeed;
        int32 Diameter;
        if (FParse::Value(FCommandLine::Get(), TEXT("GHDebugTerrainSeed="), OverrideSeed))
            TerrainSeed = OverrideSeed;
        if (FParse::Value(FCommandLine::Get(), TEXT("GHDebugDiameter="), Diameter) && Diameter >= 180 && Diameter <= 240)
            Home.DiameterM = Diameter;
    }
    GeneratorVersion = GH::Planet::FHomeTerrain::GeneratorVersion;
}
