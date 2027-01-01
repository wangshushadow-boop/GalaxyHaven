#if WITH_DEV_AUTOMATION_TESTS

#include "Async/ParallelFor.h"
#include "Data/GHPlanetRows.h"
#include "Engine/World.h"
#include "Galaxy/GalaxyMap.h"
#include "Galaxy/GHGalaxyChart.h"
#include "Planet/GHPlanetCatalog.h"
#include "Misc/AutomationTest.h"
#include "Planet/GHHomeTerrain.h"
#include "Planet/GHOreVeins.h"
#include "Planet/GHPlanetSpace.h"
#include <gametools/planet/drainage.hpp>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHPlanetCatalogTest, "GalaxyHaven.Chart.Generation.Catalog",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FGHPlanetCatalogTest::RunTest(const FString&)
{
    const auto* Published = GetDefault<UGHPlanetCatalog>();
    const auto* Home = Published->Find(TEXT("H1"));
    const auto* Site = Published->Find(TEXT("A2"));
    const auto* Hill = Published->Find(TEXT("B1"));
    const auto* Hub = Published->StartSite({}, false);
    if (!TestTrue(TEXT("正式入口为中央主星"), Hub && Hub->Id == TEXT("C") &&
        Hub->Role == EGHPlanetRole::Hub && Site && Hill)) return false;
    TestTrue(TEXT("基础航班双向免费，旋臂拓扑不限制从主星直达"), Published->CanFly(Hub->Id, Site->Id) &&
        Published->CanFly(Site->Id, Hub->Id) && !Published->CanFly(Site->Id, Hill->Id) &&
        !Published->CanFly(Hub->Id, TEXT("H1")) && !Published->CanFly(Hub->Id, Hub->Id) &&
        !Published->CanFly(Hub->Id, TEXT("C1")));
    TestTrue(TEXT("边境星争夺不开放普通降落和跨星航班"), !Published->Find(TEXT("F1")) &&
        !Published->StartSite(TEXT("F1"), false) && !Published->CanFly(TEXT("C"), TEXT("F1")));
    TestTrue(TEXT("货运站仅限主星和可达资源星"), Published->IsFreightStop(Hub->Id) &&
        Published->IsFreightStop(Site->Id) && !Published->IsFreightStop(TEXT("F1")) &&
        !Published->IsFreightStop(TEXT("H1")) && !Published->IsFreightStop(TEXT("H2")));
    TestTrue(TEXT("测试家园仅在开发配置启用时可访问"), Home ?
        Home->Role == EGHPlanetRole::TestHome && Published->CanFly(Hub->Id, Home->Id, true) :
        !Published->StartSite(TEXT("H1"), false) && !Published->CanFly(Hub->Id, TEXT("H1"), true));

    for (const auto* Id : {TEXT("H2"), TEXT("H3")})
    {
        const auto* Private = Published->Find(Id);
        TestTrue(TEXT("正式家园可选两种地貌，仅准从主星乘船，不得用启动参数或测试星绕行"),
            Private && Private->Role == EGHPlanetRole::Home && Private->Allows(TEXT("Home"), 200) &&
            Private->Allows(TEXT("Arid"), 200) && !Private->Allows(TEXT("Forest"), 200) &&
            !Published->StartSite(Id, false) && !Published->StartSite(Id, true) &&
            Published->CanFly(Hub->Id, Id) && Published->CanFly(Id, Hub->Id) &&
            !Published->CanFly(Site->Id, Id) && !Published->CanFly(Id, TEXT("H1"), true) &&
            !Published->CanFly(Hub->Id, Id, true));
    }
    TestFalse(TEXT("私人星之间须经主星"), Published->CanFly(TEXT("H2"), TEXT("H3")));
    TestTrue(TEXT("正式家园和资源星纳入烘焙，排除 H1"),
        UGHPlanetCatalog::WorldPackage(TEXT("H2")).EndsWith(TEXT("/Live/GH_H2")) &&
        UGHPlanetCatalog::WorldPackage(TEXT("A1")).EndsWith(TEXT("/Live/GH_A1")) &&
        !UGHPlanetCatalog::WorldPackage(TEXT("H1")).Contains(TEXT("/Live/")));

    // 用局部副本检查非默认节点，避免更改已加载的正式目录。
    auto* Draft = NewObject<UGHPlanetCatalog>();
    Draft->Policies = Published->Policies;
    Draft->Planets = {Home ? *Home : *Hill, *Site, *Hub};
    Draft->DefaultId = Hub->Id;
    Draft->ResourceForests = {TEXT("Forest"), TEXT("CopperHill")};
    const TSet<FString> Names{TEXT("Hub"), TEXT("Home"), TEXT("Arid"), TEXT("Forest"), TEXT("CopperHill")};
    TestTrue(TEXT("主星为默认星球，调试预设独立指向家园"), Draft->Validate(Names).IsEmpty() &&
        Draft->StartSite({}, false) == &Draft->Planets[2] && Draft->StartSite({}, true) == (Home ? &Draft->Planets[0] : nullptr));
    TestNull(TEXT("预设不允许同时指定公共星"), Draft->StartSite(TEXT("A2"), true));
    Draft->Planets.Add(*Site);
    TestFalse(TEXT("重复的公共星球编号不可开服"), Draft->Validate(Names).IsEmpty());
    Draft->Planets.Last() = *Hill;
    auto& Extra = Draft->Planets.Last();
    Extra.Id = TEXT("B2");
    TestTrue(TEXT("复制铜丘定义并改星位即可复用模板、策略和物种"), Draft->Validate(Names).IsEmpty() &&
        Draft->StartSite(Extra.Id, false) == &Extra && Extra.Streaming == TEXT("Wide") &&
        Draft->IsFreightStop(Extra.Id) && Draft->CanFly(Hub->Id, Extra.Id) &&
        Draft->CanFly(Extra.Id, Hub->Id) && !Draft->CanFly(Site->Id, Extra.Id) &&
        Extra.WildMonsterIds == TArray<int32>{6102} && Extra.Allows(TEXT("CopperHill"), Extra.DiameterFor(3141)) &&
        Extra.Allows(TEXT("CopperHill"), 400) && Extra.Allows(TEXT("CopperHill"), 600) &&
        !Extra.Allows(TEXT("CopperHill"), 399) && !Extra.Allows(TEXT("CopperHill"), 601));
    auto& PublicSite = Draft->Planets[1];
    PublicSite.Id = Draft->DefaultId = TEXT("A9");
    TestTrue(TEXT("公共节点不存在时目录预检失败"), !Draft->StartSite({}, false) && !Draft->Validate(Names).IsEmpty());
    PublicSite.Id = Site->Id;
    Draft->DefaultId = Hub->Id;
    TestTrue(TEXT("苔谷默认直径与原星图一致"), PublicSite.DiameterFor(2026) == 535);
    PublicSite.MinDiameterM = PublicSite.MaxDiameterM = 500;
    TestTrue(TEXT("固定直径不受银河种子影响"), Draft->Validate(Names).IsEmpty() &&
        PublicSite.DiameterFor(2026) == 500 && PublicSite.DiameterFor(0) == 500 && PublicSite.DiameterFor(MAX_uint32) == 500);
    Draft->DefaultId = Site->Id;
    TestFalse(TEXT("资源星不能充当主星"), Draft->Validate(Names).IsEmpty());
    Draft->DefaultId = Hub->Id;
    PublicSite.Role = EGHPlanetRole::Hub;
    TestFalse(TEXT("旋臂不能冒用主星角色"), Draft->Validate(Names).IsEmpty());
    PublicSite.Role = EGHPlanetRole::Resource;
    Draft->ResourceForests.Add(TEXT("Forest"));
    TestFalse(TEXT("拒绝资源林模板重复登记"), Draft->Validate(Names).IsEmpty());
    Draft->ResourceForests.Pop();

    auto& D = Draft->Planets[0];
    for (int32 Diameter : {-1, D.MinDiameterM - 1, D.MaxDiameterM + 1})
    {
        D.DefaultDiameterM = Diameter;
        TestTrue(TEXT("拒绝越界默认直径"), !Draft->Find(D.Id) && !Draft->Validate(Names).IsEmpty());
    }
    for (int32 Diameter : {0, D.MinDiameterM, D.MaxDiameterM})
    {
        D.DefaultDiameterM = Diameter;
        TestTrue(TEXT("允许按种子选取或指定边界直径"), Draft->Find(D.Id) && Draft->Validate(Names).IsEmpty());
    }
    D.DefaultDiameterM = 0;
    D.MinDiameterM = 0;
    TestNull(TEXT("直径下限须为正数"), Draft->Find(D.Id));
    D.MinDiameterM = D.MaxDiameterM + 1;
    TestNull(TEXT("拒绝反向直径区间"), Draft->Find(D.Id));
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHPlanetSamplingTest, "GalaxyHaven.Chart.Generation.Sampling",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FGHPlanetSamplingTest::RunTest(const FString&)
{
    using namespace GH::Planet;
    const auto G = DescribePlanet(TEXT("H1"), 200, 0, 0, TEXT("Home"));
    if (!TestTrue(TEXT("地表种子零有效"), G.IsSet())) return false;
    auto Invalid = *G;
    --Invalid.GeneratorVersion;
    TestFalse(TEXT("拒绝旧版本"), FHomeTerrain::Create(Invalid).IsValid());
    Invalid = *G;
    Invalid.ConfigCRC ^= 1;
    TestFalse(TEXT("拒绝不同模板摘要"), FHomeTerrain::Create(Invalid).IsValid());
    for (int32 D : {179, 241})
        TestFalse(TEXT("家园直径越界"), DescribePlanet(TEXT("H1"), D, 1, 0, TEXT("Home")).IsSet());
    for (int32 D : {399, 601})
        TestFalse(TEXT("初林直径越界"), DescribePlanet(TEXT("A1"), D, 1, 0, TEXT("Forest")).IsSet());
    TestTrue(TEXT("拒绝错配的模板、未知编号和越界候选"),
        !DescribePlanet(TEXT("A1"), 500, 1, 0, TEXT("Home")) &&
        !DescribePlanet(TEXT("H1"), 200, 1, 0, TEXT("Forest")) &&
        !DescribePlanet(TEXT("a1"), 500, 1, 0, TEXT("Forest")) &&
        !DescribePlanet(TEXT("H1"), 200, 1, -1, TEXT("Home")) &&
        !DescribePlanet(TEXT("H1"), 200, 1, MAX_int32, TEXT("Home")) &&
        !DescribePlanet(TEXT("H2"), 200, 1, MAX_int32, TEXT("Home")));

    const auto* Catalog = GetDefault<UGHPlanetCatalog>();
    const auto* FirstSite = Catalog->Find(TEXT("A1"));
    const auto* SecondSite = Catalog->Find(TEXT("A2"));
    const auto Extra = DescribePlanet(TEXT("A2"), 500, GH::Galaxy::Sample(2026, "A2/surface"), 0, TEXT("Forest"));
    if (!TestTrue(TEXT("苔谷沿用初林加载策略"), FirstSite && SecondSite && Extra &&
        FirstSite->Streaming == SecondSite->Streaming && !Catalog->Find(TEXT("Unknown")))) return false;
    FGHGalaxyChart Chart;
    Chart.Generation = *Extra;
    for (const TCHAR* Name : {TEXT("C"), TEXT("A1"), TEXT("A2")})
    {
        auto& Node = Chart.Planets.AddDefaulted_GetRef();
        Node.Id = Name;
        Node.DiameterM = 500;
        Node.Previous = Chart.Planets.Num() - 2;
        Node.bFree = Chart.Planets.Num() == 2;
    }
    TestTrue(TEXT("公共星允许经过上游节点"), Chart.LandingNode(*SecondSite).IsSet());
    const auto* HomeSite = Catalog->Find(TEXT("H1"));
    if (!TestNotNull(TEXT("已登记家园星位"), HomeSite)) return false;
    auto& HomeNode = Chart.Homes.AddDefaulted_GetRef();
    HomeNode.Id = HomeSite->Id;
    HomeNode.DiameterM = G->DiameterM;
    HomeNode.bHome = true;
    HomeNode.Previous = 0;
    Chart.Generation = *G;
    TestTrue(TEXT("从公共星图切换到独立家园"), Chart.LandingNode(*HomeSite).IsSet());
    HomeNode.Previous = 1;
    TestFalse(TEXT("家园不能冒用公共航线"), Chart.LandingNode(*HomeSite).IsSet());
    HomeNode.Previous = 0;
    Chart.Generation = *Extra;
    TestTrue(TEXT("公共星与家园目录可共存"), Chart.LandingNode(*SecondSite).IsSet());
    auto& Border = Chart.Planets.AddDefaulted_GetRef();
    Border.bFrontier = true;
    Border.Id = TEXT("F1");
    Border.Previous = 0;
    Border.DiameterM = 500;
    TestTrue(TEXT("战区独立于普通航线且未读档前不开放"), Chart.HasFrontier() &&
        Border.FrontierPhase == EGHFrontierPhase::Offline && Chart.LandingNode(*SecondSite).IsSet());
    FGHFrontier Zone;
    TestTrue(TEXT("读档后开放"), Chart.UpdateFrontier(&Zone) && Border.FrontierPhase == EGHFrontierPhase::Open);
    Zone.Target = TEXT("F1");
    Zone.North.Pilot = TEXT("pilot");
    Zone.South.Pilot = TEXT("guest");
    Zone.Winner = Zone.North.Pilot;
    Zone.Round = 1;
    Zone.Phase = EGHFrontierPhase::Occupied;
    Zone.Result = EGHFrontierResult::Surrender;
    Zone.Until = 200;
    TestTrue(TEXT("仅战区显示占领，重复发布不会更新星图"), Chart.UpdateFrontier(&Zone) &&
        Border.Occupier == Zone.Winner && !Chart.UpdateFrontier(&Zone) && Chart.Planets[0].Occupier.IsEmpty() &&
        HomeNode.Occupier.IsEmpty());
    auto InvalidTarget = Zone;
    InvalidTarget.Target = TEXT("H2");
    InvalidTarget.Winner = InvalidTarget.South.Pilot;
    TestTrue(TEXT("拒绝切换到家园目标"), !Chart.UpdateFrontier(&InvalidTarget) && Border.Occupier == Zone.Winner);
    TestTrue(TEXT("到期落库失败时撤下控制人并暂停报名"), Chart.UpdateFrontier(nullptr) &&
        Border.Occupier.IsEmpty() && Border.FrontierPhase == EGHFrontierPhase::Offline &&
        !Chart.UpdateFrontier(nullptr));
    TestTrue(TEXT("恢复时撤销占领权，再开放时仍然中立"), GH::Coop::AdvanceFrontier(Zone, 200) &&
        Chart.UpdateFrontier(&Zone) && Border.Occupier.IsEmpty() && Border.FrontierPhase == EGHFrontierPhase::Recovery &&
        GH::Coop::AdvanceFrontier(Zone, 230) && Chart.UpdateFrontier(&Zone) && Border.Occupier.IsEmpty() &&
        Border.FrontierPhase == EGHFrontierPhase::Open);
    Border.bFree = true;
    TestFalse(TEXT("拒绝免费航线冒用轨道战区"), Chart.LandingNode(*SecondSite).IsSet());
    Chart.Planets.Pop();
    Chart.Planets[0].Id = TEXT("X");
    TestFalse(TEXT("位于原点的其他节点不能代替中央主星"), Chart.LandingNode(*SecondSite).IsSet());
    Chart.Planets[0].Id = TEXT("c");
    TestFalse(TEXT("主星编号区分大小写"), Chart.LandingNode(*SecondSite).IsSet());
    Chart.Planets[0].Id = TEXT("C");
    Chart.Planets[0].bFree = true;
    TestFalse(TEXT("主星没有来自上游的免费航线"), Chart.LandingNode(*SecondSite).IsSet());
    Chart.Planets[0].bFree = false;
    ++Chart.Planets.Last().DiameterM;
    TestFalse(TEXT("拒绝星图与生成描述冲突"), Chart.LandingNode(*SecondSite).IsSet());
    --Chart.Planets.Last().DiameterM;
    Chart.Planets.Last().Previous = 2;
    TestFalse(TEXT("拒绝循环航线"), Chart.LandingNode(*SecondSite).IsSet());
    auto InvalidPolicy = *Catalog->Policy(SecondSite->Streaming);
    InvalidPolicy.CacheM = InvalidPolicy.ActiveM - 1;
    TestFalse(TEXT("拒绝反向半径"), InvalidPolicy.Valid());
    Invalid = *Extra;
    Invalid.PlanetId = TEXT("A1");
    TestFalse(TEXT("同模板也不能互换描述"), FHomeTerrain::Create(Invalid).IsValid());

    const auto First = FHomeTerrain::Create(*G);
    const auto Again = FHomeTerrain::Create(*G);
    // 没有专服游戏状态时，全部候选都无法完成碰撞复核，不得发布最后一次尝试。
    AddExpectedError(TEXT("H1 生成失败 seed=0 diameter_m=200 candidates=8"), EAutomationExpectedErrorFlags::Contains, 1);
    auto Description = *G;
    const auto Rejected = FHomeTerrain::SelectPlanet(*GetDefault<UWorld>(), TEXT("H1"), 200, 0, TEXT("Home"), Description);
    TestTrue(TEXT("候选耗尽拒绝发布且不改描述"), !Rejected && Description == *G);
    if (!TestTrue(TEXT("两端独立重建"), First && Again)) return false;
    TestTrue(TEXT("极点与反向射线按星心方向取样"), First->Density(FIntVector(0)) == -100. &&
        First->SurfaceHeight(FVector::ZeroVector) == 0. &&
        First->SurfaceHeight(FVector::UpVector) == Again->SurfaceHeight(FVector(0,0,100)) &&
        First->SurfaceHeight(-FVector::UpVector) == Again->SurfaceHeight(FVector(0,0,-100)));

    // 先顺序扫过负坐标区块的共享面，再从另一侧逆序并行取样。
    constexpr int32 Side = FHomeTerrain::ChunkSize;
    TArray<double> Serial, Parallel;
    Serial.SetNumUninitialized((Side + 1) * (Side + 1));
    Parallel.SetNumUninitialized(Serial.Num());
    for (int32 I = 0; I < Serial.Num(); ++I)
        Serial[I] = First->Density(FIntVector(-4 * Side, I / (Side + 1), I % (Side + 1)));
    ParallelFor(Parallel.Num(), [&](int32 I)
    {
        const int32 J = Parallel.Num() - I - 1;
        const FIntVector Origin(-5 * Side, 0, 0);
        Parallel[J] = Again->Density(Origin + FIntVector(Side, J / (Side + 1), J % (Side + 1)));
    });
    TestTrue(TEXT("区块顺序和并行调度不改变边界密度"), Serial == Parallel);
    for (double D : Serial)
        if (!TestTrue(TEXT("天然密度按毫米量化"), FMath::Abs(D * 1000. - FMath::RoundToDouble(D * 1000.)) < 1.e-7))
            return false;
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHPlanetOreTest, "GalaxyHaven.Chart.Generation.Ore",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FGHPlanetOreTest::RunTest(const FString&)
{
    using namespace GH::Planet;
    using namespace GH::Inventory;
    FGHPlanetTemplateRow Forest, Hill;
    const auto Grid = gametools::planet::SphereGrid::build(4);
    if (!Grid || !GH::Data::ReadPlanetTemplate(TEXT("Forest"), Forest).IsEmpty() ||
        !GH::Data::ReadPlanetTemplate(TEXT("CopperHill"), Hill).IsEmpty()) return false;

    // 同一矿带、球网与埋深只替换铜阈值，排除任务洞、表土和施工覆盖。
    int32 Added = 0;
    for (uint32 Seed : {2026u, 3141u})
    {
        const FOreVeins Veins(GH::Galaxy::Sample(GH::Galaxy::Sample(Seed, "B1/surface"), "candidate/0"));
        for (double Radius : {200., 250., 300.})
            for (auto P : Grid->directions())
            {
                for (auto& V : P) V *= Radius - 12.;
                const auto Old = Veins.Material(P, 12., Forest.CopperMaxGrade);
                const auto New = Veins.Material(P, 12., Hill.CopperMaxGrade);
                if (Old == New) continue;
                if (!TestTrue(TEXT("富铜只把部分石材转为铜矿"), Old == Stone && New == CopperOre)) return false;
                ++Added;
            }
    }
    return TestTrue(TEXT("天然铜矿采样点确有增加"), Added > 0);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHPlanetDrainageTest, "GalaxyHaven.Chart.Generation.Drainage",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FGHPlanetDrainageTest::RunTest(const FString&)
{
    using namespace gametools::planet;
    const auto Grid = SphereGrid::build(0);
    if (!Grid) return false;
    // 正二十面体上 1 和 5 邻接湖点 0，8 位于低谷 1 的背面。
    std::vector<Catchment> Cells(Grid->directions().size());
    Cells[0] = {-2, false, 1};
    Cells[1] = {-1, false, 2};
    Cells[5].runoff_l = 8;
    Cells[8].runoff_l = 4;
    const auto Areas = vertex_areas(*Grid, 1.);
    if (!Areas) return false;
    for (size_t I = 0; I < Cells.size(); ++I) Cells[I].area_m2 = (*Areas)[I];
    const auto Flows = drainage(*Grid, Cells, 0);
    if (!TestTrue(TEXT("汇流成功"), Flows.has_value())) return false;
    TestTrue(TEXT("支流在汇点只计一次"), (*Flows)[1].liters == 6 && (*Flows)[5].liters == 8 &&
        (*Flows)[0].liters == 15 && !(*Flows)[0].downstream);
    TestTrue(TEXT("零产流点也计入全球汇水面积"), FMath::IsNearlyEqual((*Flows)[0].area_m2, 4. * UE_DOUBLE_PI));
    for (uint32 Source = 1; Source < Flows->size(); ++Source)
    {
        uint32 I = Source;
        for (size_t Step = 0; Step < Flows->size() && I && I < Flows->size(); ++Step)
            I = (*Flows)[I].downstream.value_or(MAX_uint32);
        TestEqual(TEXT("平地也无环且都汇入指定湖"), I, 0u);
    }
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHPlanetEcologyTest, "GalaxyHaven.Chart.Generation.Ecology",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FGHPlanetEcologyTest::RunTest(const FString&)
{
    using namespace GH::Planet;
    struct FCase { const TCHAR* Id; const TCHAR* Template; int32 Diameter; };
    const FCase Worlds[] = {{TEXT("H1"), TEXT("Home"), 180}, {TEXT("H1"), TEXT("Arid"), 240},
        {TEXT("A1"), TEXT("Forest"), 400}, {TEXT("A1"), TEXT("Forest"), 500}, {TEXT("A1"), TEXT("Forest"), 600},
        {TEXT("A2"), TEXT("Forest"), 500}, {TEXT("B1"), TEXT("CopperHill"), 500}};
    for (const auto& World : Worlds)
    {
        AddInfo(FString::Printf(TEXT("%s %s %d m"), World.Id, World.Template, World.Diameter));
        FGHPlanetTemplateRow Config;
        const auto Error = GH::Data::ReadPlanetTemplate(World.Template, Config);
        if (!TestTrue(TEXT("模板有效"), Error.IsEmpty())) return false;
        const bool bForest = Config.bResourceForest;
        const uint32 Seed = GH::Galaxy::Sample(2026, std::string(TCHAR_TO_UTF8(World.Id)) + "/surface");
        TSharedPtr<FHomeTerrain> Field, Copy;
        for (int32 I = 0; I < Config.CandidateLimit; ++I)
        {
            const auto G = DescribePlanet(World.Id, World.Diameter, Seed, I, World.Template);
            if (!TestTrue(TEXT("合法候选可描述"), G.IsSet())) return false;
            Field = FHomeTerrain::Create(*G);
            if (!Field) continue;
            Copy = FHomeTerrain::Create(*G);
            break;
        }
        if (!TestTrue(TEXT("至少有一个候选可复现"), Field && Copy)) return false;
        TestTrue(TEXT("材料、生态和路线校验一致"), Field->MaterialCRC() == Copy->MaterialCRC() &&
            Field->EnvironmentCRC() == Copy->EnvironmentCRC() && Field->LandmarkCRC() == Copy->LandmarkCRC());
        TestEqual(TEXT("地表直径"), Field->Radius() * 2., double(World.Diameter));
        TestEqual(TEXT("单株可采木材"), Field->TreeWood(), Config.TreeWood);
        const auto Grid = gametools::planet::SphereGrid::build(bForest ? 6 : 4);
        if (!Grid) return false;
        bool bLake = false, bRiver = false, bThinner = false, bThicker = false;
        for (const auto& Direction : Grid->directions())
        {
            const FVector Unit = FromPointM(Direction);
            FEnvironment Env;
            const double Height = Field->SurfaceHeight(Unit, &Env);
            if (!TestTrue(TEXT("几何与环境共用天然高度，土厚和湿度有界"),
                Height == Copy->SurfaceHeight(Unit) && FMath::Abs(Height) <= Config.ReliefM &&
                FMath::IsWithinInclusive(Env.SoilDepthM, 0., Config.SoilDepthM + 1.5) &&
                FMath::IsWithinInclusive(Env.Moisture, 0., 1.) &&
                FMath::IsFinite(Env.RegionalGrade) && Env.RegionalGrade >= 0.)) return false;
            bLake |= Env.Lake > 0.;
            bRiver |= Env.River > 0.;
            bThinner |= Env.SoilDepthM < Config.SoilDepthM;
            bThicker |= Env.SoilDepthM > Config.SoilDepthM;
        }
        TestTrue(TEXT("湿润模板河湖俱全，干旱模板无河湖"), bLake == (Config.RunoffPercent > 0) && bRiver == bLake);
        TestTrue(TEXT("湿润和干旱样板均有土层减薄和坡脚堆积"), bThinner && bThicker);
        const auto& Landmarks = Field->Landmarks();
        const auto Target = Landmarks.Training;
        const auto Span = FVector::ForwardVector * 7.;
        TestTrue(TEXT("只有资源星保护训练场，笔刷穿越与坍塌采样适用同一规则"),
            Landmarks.InTrainingGround(EGHPlanetRole::Resource, Target, Target) &&
            Landmarks.InTrainingGround(EGHPlanetRole::Resource, Target - Span, Target + Span) &&
            !Landmarks.InTrainingGround(EGHPlanetRole::Home, Target, Target) &&
            !Landmarks.InTrainingGround(EGHPlanetRole::Home, Target - Span, Target + Span, 2.) &&
            !Landmarks.InTrainingGround(EGHPlanetRole::TestHome, Target, Target));
        for (const FVector& Protected : {Landmarks.Plateau, Landmarks.Pass, Landmarks.Mouth, Landmarks.Mine})
        {
            const auto Env = Field->Environment(Protected);
            TestTrue(TEXT("地标保留初始土厚，河湖与岸带不穿过保护区"),
                Env.SoilDepthM == Config.SoilDepthM && Env.River == 0. && Env.Lake == 0. && Env.Bank == 0.);
        }

        const auto Trees = Field->Trees();
        const int32 Limit = bForest ? FMath::RoundToInt32(MaxHomeTrees * FMath::Square(World.Diameter / 600.)) : 768;
        TestTrue(TEXT("交互树量不超过面积预算"), Trees.Num() > 0 && Trees.Num() <= Limit);
        double Nearest = MAX_dbl;
        for (int32 I = 0; I < Trees.Num(); ++I)
        {
            const auto& Tree = Trees[I];
            const auto Env = Field->Environment(Tree.RootM);
            if (!TestTrue(TEXT("树号唯一，避开河湖床、薄土、陡坡、台地和洞口"), Tree.Id > (I ? Trees[I-1].Id : 0) &&
                !Env.WaterBed() && Env.SoilDepthM > .45 && Env.RegionalGrade < .65 &&
                FVector::Dist(Tree.RootM, Field->Landmarks().Plateau) > Config.PlateauRadiusM &&
                FVector::Dist(Tree.RootM, Field->Landmarks().Mouth) >= 5.)) return false;
            for (int32 J = 0; J < I; ++J)
                Nearest = FMath::Min(Nearest, FVector::DistSquared(Tree.RootM, Trees[J].RootM));
        }
        TestTrue(TEXT("穷举跨格、跨块和同块树间距"), Nearest >= FMath::Square(double(Config.TreeSpacingM)));
        if (!bForest)
        {
            TestTrue(TEXT("家园不发布资源星路线"), Field->Routes().IsEmpty());
            continue;
        }

        const auto& Sites = Field->Landmarks();
        TestTrue(TEXT("训练场沿已验收的山口通路布置，位于航站保护区外"),
            Field->ApproachTrail().Contains(Sites.Training) &&
            FVector::Dist(Sites.Training, Sites.Plateau) * 100. > SafeRadiusCm);
        const auto Routes = Field->Routes();
        const auto* Wood = Routes.FindByPredicate([](const auto& R){ return R.Kind == EResourceRoute::Wood; });
        const auto* Copper = Routes.FindByPredicate([](const auto& R){ return R.Kind == EResourceRoute::Copper; });
        if (!TestTrue(TEXT("资源林有两条独立可用的采集路线"), Routes.Num() == 2 && Wood && Copper &&
            Wood->PointsM.Num() >= 2 && Copper->PointsM.Num() >= 2)) return false;
        for (const auto& Route : Routes)
        {
            double Length = 0.;
            for (int32 I = 1; I < Route.PointsM.Num(); ++I)
                Length += FVector::Dist(Route.PointsM[I-1], Route.PointsM[I]);
            TestTrue(TEXT("从台地出发并计入沿途转折"), Route.PointsM[0] == Sites.Plateau &&
                Length > 0. && FMath::IsNearlyEqual(Length, Route.LengthM));
        }
        TestTrue(TEXT("采矿经山口和洞口抵达洞底"), Copper->PointsM.Contains(Sites.Pass) &&
            Copper->PointsM.Contains(Sites.Mouth) && Copper->PointsM.Last() == Sites.Mine);
        const FVector End = Wood->PointsM.Last();
        TestTrue(TEXT("河岸林离开台地至少两成半径，实际路长不超过八成半径"),
            FVector::Dist(End, Sites.Plateau) >= .2 * Field->Radius() && Wood->LengthM <= .8 * Field->Radius());
        for (const auto& Point : Wood->PointsM)
            if (!TestFalse(TEXT("木材路线节点避开水床"), Field->Environment(Point).WaterBed())) return false;
        TArray<int32> Expected;
        bool bNear = false;
        for (const auto& Tree : Trees)
        {
            const double Distance = FVector::Dist(Tree.RootM, End);
            bNear |= Distance <= 4.;
            if (Distance <= 14.) Expected.Add(Tree.Id);
        }
        TestTrue(TEXT("岸边四米内有树，十四米内至少两棵，清单无遗漏或虚构"), Field->Environment(End).Bank > 0. &&
            bNear && Expected.Num() >= 2 && Expected == Wood->TreeIds);
    }
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHPlanetHubTest, "GalaxyHaven.Chart.Generation.Hub",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FGHPlanetHubTest::RunTest(const FString&)
{
    using namespace GH::Planet;
    FGHPlanetTemplateRow Config;
    if (!TestTrue(TEXT("主星独立模板不含采集产出"), GH::Data::ReadPlanetTemplate(TEXT("Hub"), Config).IsEmpty() &&
        Config.Role == EGHPlanetRole::Hub && !Config.bResourceForest && !Config.MinCopper &&
        !Config.MinStone && !Config.TreeWood)) return false;
    for (int32 D : {799, 1201})
        TestFalse(TEXT("拒绝主星直径越界"), DescribePlanet(TEXT("C"), D, 1, 0, TEXT("Hub")).IsSet());
    for (uint32 Seed : {2026u, 3141u})
    for (int32 Diameter : {800, 1000, 1200})
    {
        AddInfo(FString::Printf(TEXT("C seed=%u diameter=%d"), Seed, Diameter));
        TSharedPtr<FHomeTerrain> Field, Copy;
        for (int32 I = 0; I < Config.CandidateLimit; ++I)
        {
            const auto G = DescribePlanet(TEXT("C"), Diameter, GH::Galaxy::Sample(Seed, "C/surface"), I, TEXT("Hub"));
            if (!G) return false;
            Field = FHomeTerrain::Create(*G);
            if (!Field) continue;
            Copy = FHomeTerrain::Create(*G);
            break;
        }
        if (!TestTrue(TEXT("合法尺寸可重复生成"), Field && Copy && Field->Radius() == Diameter * .5)) return false;
        const auto& Sites = Field->Landmarks();
        TestTrue(TEXT("独立重建环境、材料和站点一致"), Field->EnvironmentCRC() == Copy->EnvironmentCRC() &&
            Field->MaterialCRC() == Copy->MaterialCRC() && Field->LandmarkCRC() == Copy->LandmarkCRC());
        TestTrue(TEXT("主星无需矿洞、训练场或采集路线"), Sites.Mouth.IsZero() && Sites.Mine.IsZero() &&
            Sites.Pass.IsZero() && Sites.Training.IsZero() && Field->ApproachTrail().IsEmpty() &&
            Field->Routes().IsEmpty() && Sites.OrbitFocus() == Sites.Plateau);
        TestTrue(TEXT("站点互不重叠，双人落点错开"), FVector::Dist(Sites.Service, Sites.Port) > 8. &&
            FVector::Dist(Sites.Landing[0], Sites.Landing[1]) > 2.);
        for (FVector P : {Sites.Landing[0], Sites.Landing[1], Sites.Plateau, Sites.Service, Sites.Port})
        {
            TestTrue(TEXT("落点和站点位于干燥平坦的台地内"), FVector::Dist(P, Sites.Plateau) <= Config.PlateauRadiusM &&
                !Field->Environment(P).WaterBed() && FMath::Abs(P.Size() - Field->Radius() - Field->SurfaceHeight(P)) <= .002);
        }
        TestTrue(TEXT("装饰树木不超过同步上限"), Field->Trees().Num() <= MaxHomeTrees && !Field->TreeWood());
        for (const auto& Tree : Field->Trees())
            if (!TestFalse(TEXT("装饰树不侵入广场"), Field->IsReserved(Tree.RootM))) return false;
    }
    return !HasAnyErrors();
}

#endif
