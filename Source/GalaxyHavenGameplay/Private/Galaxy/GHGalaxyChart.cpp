#include "Galaxy/GHGalaxyChart.h"
#include "Galaxy/GHGalaxySubsystem.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Galaxy/GHGalaxyHost.h"
#include "Home/GHHomeWorld.h"
#include "Home/GHHomeStore.h"
#include "Galaxy/GHWorldCatalogs.h"
#include "Data/GHPlanetRows.h"
#include "Inventory/GHMaterials.h"
#include "Debug/GHDebug.h"
#include "Engine/World.h"
#include "Planet/GHHomeTerrain.h"
#include "Planet/GHPlanetCatalog.h"

TSharedPtr<GH::Planet::FHomeTerrain> FGHGalaxyChart::Generate(const UWorld& World, TArray<uint8>& SavedWorld)
{
    bFailed = true;
    const auto* Galaxy = World.GetSubsystem<UGHGalaxySubsystem>();
    const auto* Map = Galaxy ? Galaxy->GetPublicMap() : nullptr;
    if (!Map) return nullptr;

    const auto* Catalog = GetDefault<UGHPlanetCatalog>();
    // 启动参数仅指定入口世界。异星目的地由专服目录决定。
    const auto* Child = Cast<UGHPlanetGameInstance>(World.GetGameInstance());
    const TCHAR* Args = Child ? TEXT("") : FCommandLine::Get();
    FString Requested, TemplateId, Diameter, PresetSeed, PresetDiameter;
    const bool bPlanet = FParse::Value(Args, TEXT("GHPlanet="), Requested);
    const bool bTemplate = FParse::Value(Args, TEXT("GHPlanetTemplate="), TemplateId);
    const bool bDiameter = FParse::Value(Args, TEXT("GHPlanetDiameter="), Diameter);
    const bool bSeed = FParse::Value(Args, TEXT("GHDebugTerrainSeed="), PresetSeed);
    const bool bSize = FParse::Value(Args, TEXT("GHDebugDiameter="), PresetDiameter);
    const bool bPreset = bSeed || bSize;
    const auto* Definition = Child ? Catalog->Find(Child->Planet) : Catalog->StartSite(Requested, bPreset);
    if (!Definition || (bPlanet && Requested.IsEmpty()) || (bTemplate && TemplateId.IsEmpty()) ||
        (bPreset && (!GH::Debug::Enabled() || bDiameter || bTemplate)))
    {
        UE_LOG(LogTemp, Error, TEXT("登陆星球或家园预设无效或冲突 planet=%s preset=%d"), *Requested, int32(bPreset));
        return nullptr;
    }
    const FString& Id = Definition->Id;
    if (Definition->Role == EGHPlanetRole::Home)
    {
        if (!Child || !Child->Host) return nullptr;
        TemplateId = Child->NewTemplate;
    }
    else if (TemplateId.IsEmpty()) TemplateId = Definition->Templates[0];

    Seed = Map->Seed;
    Streaming = *Catalog->Policy(Definition->Streaming);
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
        Planet.bFrontier = Source.Kind == GH::Galaxy::EKind::Frontier;
        Planet.Arm = ToString(Source.Arm);
        Planet.Resources = ToString(Source.Resources);
        const auto* Site = Catalog->Find(Planet.Id);
        Planet.DiameterM = Site ? Site->DiameterFor(Seed) : Source.DiameterM;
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

    // 临时会话不发布私人星位，测试家园的预设不影响正式星位和地表。
    const bool bHome = Definition->HomeSlot > 0;
    uint32 TerrainSeed = 0;
    int32 DiameterM;
    auto LocalMap = *Map;
    for (const auto& Site : Catalog->Planets)
    {
        const bool bTest = Site.Role == EGHPlanetRole::TestHome;
        if (bTest)
        {
            if (Site.Id != (Child && Child->Host ? Child->Host->Entry : Id)) continue;
        }
        else if (Site.Role != EGHPlanetRole::Home || !GH::Home::LoadRegistry.IsBound()) continue;
        if (!GH::Galaxy::TryAddHome(LocalMap, Site.HomeSlot)) return nullptr;
        const auto& Source = LocalMap.Planets.back();
        auto& Home = Homes.AddDefaulted_GetRef();
        Home.Id = Site.Id;
        Home.Name = bTest ? TEXT("测试家园") : TEXT("家园 ") + Site.Id;
        Home.Previous = 0;
        Home.bHome = true;
        Home.Position = FVector2f(Source.X, Source.Y) / float(GH::Galaxy::DiskRadius);
        Home.DiameterM = Site.DiameterFor(Seed);
        if (Site.Id == Id) TerrainSeed = Source.TerrainSeed;
    }
    if (bHome)
    {
        DiameterM = Definition->DiameterFor(Seed);
        if (const auto* Tuning = World.GetSubsystem<UGHDebugTuning>(); Tuning && Definition->Role == EGHPlanetRole::TestHome)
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
        DiameterM = Planets[Indices.FindChecked(Id)].DiameterM;
    }

    // 显式指定的测试世界优先。只接受完整整数，避免截断、溢出后误用合法值。
    const auto ReadNumber = [](const FString& Text, auto& Value)
    {
        return LexTryParseString(Value, *Text) && LexToString(Value) == Text;
    };
    if ((bSeed && !ReadNumber(PresetSeed, TerrainSeed)) ||
        (bSize && !ReadNumber(PresetDiameter, DiameterM)) ||
        (bDiameter && !ReadNumber(Diameter, DiameterM))) return nullptr;
#if WITH_DEV_AUTOMATION_TESTS
    // 矩阵验收可为按需开启的目的地指定边界尺寸，仍走目录范围与生成摘要校验。
    if (Child && FParse::Value(FCommandLine::Get(), *FString::Printf(TEXT("GHTestDiameter%s="), *Id), Diameter) &&
        !ReadNumber(Diameter, DiameterM)) return nullptr;
#endif
    TSharedPtr<GH::Planet::FHomeTerrain> Field;
    if (Definition->Role == EGHPlanetRole::Home && TemplateId.IsEmpty())
    {
        // 续用签约时真正通过碰撞及落点检查的地形，不重新抽选或在坏档上建立空星。
        const auto* Site = Child->Host->Homes.Find(Id);
        if (!Site || !GH::Home::LoadWorld.IsBound() || !GH::Home::LoadWorld.Execute(Seed, *Site, SavedWorld) ||
            !GH::Home::ReadGeneration(SavedWorld, Seed, Generation) || Generation.PlanetId != Id ||
            Generation.TemplateId != Site->TemplateId || Generation.TerrainSeed != TerrainSeed) return nullptr;
        DiameterM = Generation.DiameterM;
        Field = GH::Planet::FHomeTerrain::Create(Generation);
    }
    else Field = GH::Planet::FHomeTerrain::SelectPlanet(World, Id, DiameterM, TerrainSeed, TemplateId, Generation);
    if (!Field) return nullptr;
    if (!bHome) Planets[Indices.FindChecked(Id)].DiameterM = DiameterM;
    else for (auto& Home : Homes) if (Home.Id == Id) Home.DiameterM = DiameterM;
    bFailed = false;
    return Field;
}

static bool IsFrontierNode(const FGHChartPlanet& Node)
{
    return Node.bFrontier && !Node.bHome && !Node.bFree && Node.Previous == 0 &&
        Node.Id.Equals(UTF8_TO_TCHAR(GH::Galaxy::FrontierId), ESearchCase::CaseSensitive);
}

bool FGHGalaxyChart::HasFrontier() const
{
    return Planets.ContainsByPredicate(IsFrontierNode);
}

bool FGHGalaxyChart::UpdateFrontier(const FGHFrontier* Zone)
{
    auto* Node = Planets.FindByPredicate(IsFrontierNode);
    // 权威状态在读档和提交时已完整校验，星图只核对战区目标。
    if (!Node || (Zone && !Zone->HasValidTarget())) return false;
    // 到期结算写库失败时，先撤下旧控制人，也不能提前开放下一局。
    const auto Phase = Zone ? Zone->Phase : EGHFrontierPhase::Offline;
    const FString Occupier = Phase == EGHFrontierPhase::Occupied ? Zone->Winner : FString();
    if (Node->FrontierPhase == Phase && Node->Occupier == Occupier) return false;
    Node->FrontierPhase = Phase;
    Node->Occupier = Occupier;
    return true;
}

void FGHGalaxyChart::DescribeSites(const UGHWorldCatalogs& Catalogs)
{
    // 只在发布时汇总已登记星球，未开放的星位保留旋臂概况。实时价格由当地营地报价。
    TArray<FGHPlanetTemplateRow> Rows;
    if (const auto Error = GH::Data::ReadPlanetTemplates(Rows); !Error.IsEmpty())
    {
        UE_LOG(LogTemp, Error, TEXT("星图资源读取失败 %s"), *Error);
        return;
    }
    const auto* Catalog = GetDefault<UGHPlanetCatalog>();
    const auto& Monsters = Catalogs.Monsters();
    const auto TemplateFor = [&](const FString& Id)
    {
        return Rows.FindByPredicate([&](const auto& R){ return R.TemplateId.Equals(Id, ESearchCase::CaseSensitive); });
    };
    const auto* Host = FGHGalaxyHost::For(*Catalogs.GetWorld());
    int32 MinGrade = MAX_int32;
    for (const auto& Site : Catalog->Planets)
        if (Site.Role == EGHPlanetRole::Resource)
            for (const auto& Id : Site.Templates)
                if (const auto* Row = TemplateFor(Id)) MinGrade = FMath::Min(MinGrade, Row->CopperMaxGrade);
    const auto Describe = [&](FGHChartPlanet& Node)
    {
        const auto* Site = Catalog->Find(Node.Id);
        if (!Site) return;
        const auto* Open = Host ? Host->Worlds.FindRef(Node.Id).Get() : nullptr;
        const auto* State = Open ? Open->GetGameState<AGHGalaxyGameState>() : nullptr;
        const auto* Selected = Node.Id == Generation.PlanetId ? &Generation :
            State ? &State->GetChart().Generation : nullptr;
        if (Selected) Node.DiameterM = Selected->DiameterM;
        // 私人地貌由本人的产权快照展示，回收前后的星图不能复用上户预览。
        if (Site->Role == EGHPlanetRole::Home) return;
        if (Site->Role == EGHPlanetRole::Hub)
        {
            Node.Resources = TEXT("公共安全区 · 任务中心、商店、技能中心与星港");
            return;
        }
        const auto* Row = TemplateFor(Selected ? Selected->TemplateId : Site->Templates[0]);
        if (!Row) return;
        const bool bRich = Row->CopperMaxGrade > MinGrade;
        Node.Resources = FString::Printf(TEXT("木材 %d 份/株 · %s、铁矿"), Row->TreeWood, bRich ? TEXT("富铜矿带") : TEXT("铜矿"));
        if (!Selected) Node.Resources = TEXT("预览 · ") + Node.Resources;
        TArray<FString> Species, Purchases;
        for (int32 Id : Monsters.ResolveWildMonsterIds(Site->WildMonsterIds))
            Species.Add(Monsters.Find(Id)->Label);
        for (const auto& Offer : Catalogs.Offers().Shops.Entries)
            if (Offer.Kind == EGHOfferKind::Sell && !Offer.PlanetId.IsEmpty() && Offer.AvailableAt(Node.Id))
                Purchases.AddUnique(GH::Inventory::MaterialName(Offer.Material()));
        if (!Species.IsEmpty()) Node.Resources += TEXT("\n野外物种　") + FString::Join(Species, TEXT("、"));
        if (!Purchases.IsEmpty()) Node.Resources += TEXT("\n本地收购　") + FString::Join(Purchases, TEXT("、"));
    };
    for (auto& Node : Planets) Describe(Node);
    for (auto& Node : Homes) Describe(Node);
}

TOptional<FGHChartPlanet> FGHGalaxyChart::LandingNode(const FGHPlanetDefinition& Definition) const
{
    if (Planets.IsEmpty() || !Planets[0].Id.Equals(UTF8_TO_TCHAR(GH::Galaxy::CentralId), ESearchCase::CaseSensitive) ||
        Planets[0].Previous != INDEX_NONE || Planets[0].bFree || Planets[0].Position != FVector2f::ZeroVector ||
        !Generation.PlanetId.Equals(Definition.Id, ESearchCase::CaseSensitive)) return {};
    // 生成顺序始终是主星在前，上游先于下游。验证整张航线图，排除断链和循环。
    const FGHChartPlanet* Selected = nullptr;
    TSet<FString> Ids;
    for (int32 I = 0; I < Planets.Num(); ++I)
    {
        const auto& Node = Planets[I];
        if (Node.bHome || Node.Id.IsEmpty() || Ids.Contains(Node.Id) || Node.Position.ContainsNaN() || Node.DiameterM <= 0) return {};
        Ids.Add(Node.Id);
        if (Node.bFrontier)
        {
            if (!IsFrontierNode(Node) || Node.Id == Definition.Id) return {};
            continue;
        }
        if (I && (Node.Previous < 0 || Node.Previous >= I || Planets[Node.Previous].bFrontier ||
            Node.bFree != (Node.Previous == 0))) return {};
        if (Node.Id.Equals(Definition.Id, ESearchCase::CaseSensitive)) Selected = &Node;
    }

    for (const auto& Home : Homes)
    {
        if (!Home.bHome || Home.bFrontier || Home.DiameterM <= 0 || Home.Position.ContainsNaN() || Home.Previous != 0 ||
            Home.Id.IsEmpty() || Ids.Contains(Home.Id)) return {};
        Ids.Add(Home.Id);
        if (Home.Id.Equals(Definition.Id, ESearchCase::CaseSensitive)) Selected = &Home;
    }
    if (!Selected || Selected->bHome != (Definition.HomeSlot > 0) || Selected->DiameterM != Generation.DiameterM) return {};
    return *Selected;
}
