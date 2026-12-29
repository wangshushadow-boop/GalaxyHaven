#include "Galaxy/GHGalaxyChart.h"
#include "Galaxy/GHGalaxySubsystem.h"
#include "Debug/GHDebug.h"
#include "Engine/World.h"
#include "Planet/GHHomeTerrain.h"
#include "Planet/GHPlanetCatalog.h"
#include "Settings/GHRuleDefaults.h"

TSharedPtr<GH::Planet::FHomeTerrain> FGHGalaxyChart::Generate(const UWorld& World)
{
    bFailed = true;
    const auto* Galaxy = World.GetSubsystem<UGHGalaxySubsystem>();
    const auto* Map = Galaxy ? Galaxy->GetPublicMap() : nullptr;
    if (!Map) return nullptr;

    const auto* Catalog = GetDefault<UGHPlanetCatalog>();
    const TCHAR* Args = FCommandLine::Get();
    FString Id = Catalog->DefaultId;
    FParse::Value(Args, TEXT("GHPlanet="), Id);
    const auto* Definition = Catalog->Find(Id);
    if (!Definition)
    {
        UE_LOG(LogTemp, Error, TEXT("未配置可登陆的星球 %s"), *Id);
        return nullptr;
    }

    Seed = Map->Seed;
    const auto ToString = [](std::string_view Value)
    {
        if (Value.empty()) return FString();
        const FUTF8ToTCHAR Converted(Value.data(), static_cast<int32>(Value.size()));
        return FString(Converted.Length(), Converted.Get());
    };
    const GH::Galaxy::FPlanet* PublicSite = nullptr;
    TMap<FString, int32> Indices;
    for (const auto& Source : Map->Planets)
    {
        if (Source.Kind == GH::Galaxy::EKind::Home) continue;
        FGHChartPlanet& Planet = Planets.AddDefaulted_GetRef();
        Planet.Id = ToString(Source.Id);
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
        if (Link.Access == GH::Galaxy::EAccess::Authorized) continue;
        auto& Destination = Planets[Indices.FindChecked(ToString(Link.To))];
        Destination.Previous = Indices.FindChecked(ToString(Link.From));
        Destination.bFree = Link.Access == GH::Galaxy::EAccess::Free;
    }

    // 公共星位沿用星图参数，家园独立采样，允许下局预设覆盖。
    const bool bHome = Definition->HomeSlot > 0;
    uint32 TerrainSeed;
    int32 DiameterM;
    if (bHome)
    {
        auto LocalMap = *Map;
        if (!GH::Galaxy::TryAddHome(LocalMap, Definition->HomeSlot)) return nullptr;
        const auto& Source = LocalMap.Planets.back();
        TerrainSeed = Source.TerrainSeed;
        HomePosition = FVector2f(Source.X, Source.Y) / float(GH::Galaxy::DiskRadius);
        DiameterM = GH::Defaults::NewDiameter;
        if (const auto* Tuning = World.GetSubsystem<UGHDebugTuning>())
        {
            TerrainSeed = Tuning->Configured(EGHParam::NewSeed, TerrainSeed);
            DiameterM = Tuning->Configured(EGHParam::NewDiameter, DiameterM);
        }
    }
    else
    {
        if (!PublicSite)
        {
            UE_LOG(LogTemp, Error, TEXT("公共星图中不存在 %s"), *Id);
            return nullptr;
        }
        TerrainSeed = PublicSite->TerrainSeed;
        DiameterM = PublicSite->DiameterM;
    }

    // 显式指定的测试世界优先。只接受完整整数，避免截断、溢出后误用合法值。
    const auto ReadNumber = [Args](const TCHAR* Key, auto& Value)
    {
        FString Text;
        return !FParse::Value(Args, Key, Text) || (LexTryParseString(Value, *Text) && LexToString(Value) == Text);
    };
    if (GH::Debug::Enabled() && (!ReadNumber(TEXT("GHDebugTerrainSeed="), TerrainSeed) ||
        (bHome && !ReadNumber(TEXT("GHDebugDiameter="), DiameterM)))) return nullptr;
    if (!ReadNumber(TEXT("GHPlanetDiameter="), DiameterM)) return nullptr;
    FString TemplateId = Definition->Templates[0];
    FParse::Value(Args, TEXT("GHPlanetTemplate="), TemplateId);
    auto Field = GH::Planet::FHomeTerrain::SelectPlanet(World, Id, DiameterM, TerrainSeed, TemplateId, Generation);
    if (!Field) return nullptr;
    if (!bHome) Planets[Indices.FindChecked(Id)].DiameterM = DiameterM;
    bFailed = false;
    return Field;
}

TOptional<FGHChartPlanet> FGHGalaxyChart::LandingNode(const FGHPlanetDefinition& Definition) const
{
    if (Planets.IsEmpty() || Planets[0].Previous != INDEX_NONE || Planets[0].Position != FVector2f::ZeroVector ||
        !Generation.PlanetId.Equals(Definition.Id, ESearchCase::CaseSensitive)) return {};
    // 生成顺序始终是主星在前，上游先于下游。验证整张航线图，排除断链和循环。
    const FGHChartPlanet* Selected = nullptr;
    TSet<FString> Ids;
    for (int32 I = 0; I < Planets.Num(); ++I)
    {
        const auto& Node = Planets[I];
        if (Node.Id.IsEmpty() || Ids.Contains(Node.Id) || Node.Position.ContainsNaN() || Node.DiameterM <= 0) return {};
        Ids.Add(Node.Id);
        if (I && (Node.Previous < 0 || Node.Previous >= I || Node.bFree != (Node.Previous == 0))) return {};
        if (Node.Id.Equals(Definition.Id, ESearchCase::CaseSensitive)) Selected = &Node;
    }
    if (!Definition.HomeSlot)
    {
        if (!Selected || Selected->DiameterM != Generation.DiameterM) return {};
        return *Selected;
    }
    if (Selected || HomePosition.ContainsNaN()) return {};
    FGHChartPlanet Home;
    Home.Id = Definition.Id;
    Home.Name = TEXT("共享星球");
    Home.DiameterM = Generation.DiameterM;
    Home.Position = HomePosition;
    Home.Previous = 0;
    Home.bHome = true;
    return Home;
}
