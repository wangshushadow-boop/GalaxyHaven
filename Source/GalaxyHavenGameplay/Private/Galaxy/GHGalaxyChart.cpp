#include "Galaxy/GHGalaxyChart.h"
#include "Galaxy/GHGalaxySubsystem.h"
#include "Debug/GHDebug.h"
#include "Engine/World.h"
#include "Settings/GHRuleDefaults.h"
#include "Planet/GHHomeTerrain.h"

TSharedPtr<GH::Planet::FHomeTerrain> FGHGalaxyChart::Generate(const UWorld& World)
{
    const auto* Galaxy = World.GetSubsystem<UGHGalaxySubsystem>();
    const auto* Map = Galaxy ? Galaxy->GetPublicMap() : nullptr;
    if (!Map)
    {
        bFailed = true;
        return nullptr;
    }

    Seed = Map->Seed;
    const auto ToString = [](std::string_view Value)
    {
        if (Value.empty()) return FString();
        const FUTF8ToTCHAR Converted(Value.data(), static_cast<int32>(Value.size()));
        return FString(Converted.Length(), Converted.Get());
    };
    FString Id = TEXT("H1");
    FParse::Value(FCommandLine::Get(), TEXT("GHPlanet="), Id);
    const GH::Galaxy::FPlanet* PublicSite = nullptr;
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
        if (Planet.Id.Equals(Id, ESearchCase::CaseSensitive)) PublicSite = &Source;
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
    // 一个专服只承载一个地表。初林沿用公共星图中的星位、航线和独立地表种子。
    const bool bHome = Id.Equals(TEXT("H1"), ESearchCase::CaseSensitive);
    uint32 TerrainSeed;
    int32 DiameterM;
    FString TemplateId;
    if (bHome)
    {
        auto LocalMap = *Map;
        if (!GH::Galaxy::TryAddHome(LocalMap, 1))
        {
            bFailed = true;
            return nullptr;
        }
        const auto& Source = LocalMap.Planets.back();
        TerrainSeed = Source.TerrainSeed;
        HomePosition = FVector2f(Source.X, Source.Y) / float(GH::Galaxy::DiskRadius);
        TemplateId = TEXT("Home");
        FParse::Value(FCommandLine::Get(), TEXT("GHHomeTemplate="), TemplateId);
        DiameterM = GH::Defaults::NewDiameter;
        if (const auto* Tuning = World.GetSubsystem<UGHDebugTuning>())
        {
            TerrainSeed = Tuning->Configured(EGHParam::NewSeed, TerrainSeed);
            DiameterM = Tuning->Configured(EGHParam::NewDiameter, DiameterM);
        }
    }
    else if (PublicSite && Id == TEXT("A1"))
    {
        TerrainSeed = PublicSite->TerrainSeed;
        DiameterM = PublicSite->DiameterM;
        TemplateId = TEXT("Forest");
    }
    else
    {
        UE_LOG(LogTemp, Error, TEXT("无法创建星球 %s，支持 H1 或 A1"), *Id);
        bFailed = true;
        return nullptr;
    }
    // 显式指定的测试世界优先。热改候选值不能触碰当前世界。
    if (GH::Debug::Enabled())
    {
        uint32 OverrideSeed;
        int32 Diameter;
        if (FParse::Value(FCommandLine::Get(), TEXT("GHDebugTerrainSeed="), OverrideSeed))
            TerrainSeed = OverrideSeed;
        if (bHome && FParse::Value(FCommandLine::Get(), TEXT("GHDebugDiameter="), Diameter))
            DiameterM = Diameter;
    }
    FParse::Value(FCommandLine::Get(), TEXT("GHPlanetDiameter="), DiameterM);
    auto Field = GH::Planet::FHomeTerrain::SelectPlanet(World, Id, DiameterM, TerrainSeed, TemplateId, Generation);
    if (!Field)
    {
        bFailed = true;
        return nullptr;
    }
    if (!bHome) Planets[Indices.FindChecked(Id)].DiameterM = DiameterM;
    return Field;
}
