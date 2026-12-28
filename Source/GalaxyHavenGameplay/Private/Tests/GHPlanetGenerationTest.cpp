#if WITH_DEV_AUTOMATION_TESTS

#include "Async/ParallelFor.h"
#include "Data/GHPlanetRows.h"
#include "Engine/World.h"
#include "Galaxy/GalaxyMap.h"
#include "Misc/AutomationTest.h"
#include "Planet/GHHomeTerrain.h"
#include "Planet/GHPlanetSpace.h"
#include <gametools/planet/drainage.hpp>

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
        !DescribePlanet(TEXT("H1"), 200, 1, MAX_int32, TEXT("Home")));

    const auto First = FHomeTerrain::Create(*G);
    const auto Again = FHomeTerrain::Create(*G);
    // 没有专服游戏状态时，全部候选都无法完成碰撞复核，不得发布最后一次尝试。
    AddExpectedError(TEXT("H1 生成失败 seed=0 candidates=8"), EAutomationExpectedErrorFlags::Contains, 1);
    TestFalse(TEXT("候选耗尽拒绝发布"),
        FHomeTerrain::SelectPlanet(*GetDefault<UWorld>(), TEXT("H1"), 200, 0, TEXT("Home")).IsSet());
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
    const auto Flows = drainage(*Grid, Cells, 0);
    if (!TestTrue(TEXT("汇流成功"), Flows.has_value())) return false;
    TestTrue(TEXT("支流在汇点只计一次"), (*Flows)[1].liters == 6 && (*Flows)[5].liters == 8 &&
        (*Flows)[0].liters == 15 && !(*Flows)[0].downstream);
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
        {TEXT("A1"), TEXT("Forest"), 400}, {TEXT("A1"), TEXT("Forest"), 500}, {TEXT("A1"), TEXT("Forest"), 600}};
    for (const auto& World : Worlds)
    {
        AddInfo(FString::Printf(TEXT("%s %s %d m"), World.Id, World.Template, World.Diameter));
        FGHPlanetTemplateRow Config;
        const auto Error = GH::Data::ReadPlanetTemplate(World.Template, Config);
        if (!TestTrue(TEXT("模板有效"), Error.IsEmpty())) return false;
        const bool bForest = Config.TemplateId == TEXT("Forest");
        const uint32 Seed = GH::Galaxy::Sample(2026, bForest ? "A1/surface" : "H1/surface");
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
        bool bLake = false, bRiver = false;
        for (const auto& Direction : Grid->directions())
        {
            const auto Env = Field->Environment(FromPointM(Direction));
            bLake |= Env.Lake > 0.;
            bRiver |= Env.River > 0.;
        }
        TestTrue(TEXT("湿润模板河湖俱全，干旱模板无河湖"), bLake == (Config.RunoffPercent > 0) && bRiver == bLake);

        const auto Trees = Field->Trees();
        const int32 Limit = bForest ? FMath::RoundToInt32(MaxHomeTrees * FMath::Square(World.Diameter / 600.)) : 768;
        TestTrue(TEXT("交互树量不超过面积预算"), Trees.Num() > 0 && Trees.Num() <= Limit);
        double Nearest = MAX_dbl;
        for (int32 I = 0; I < Trees.Num(); ++I)
        {
            const auto& Tree = Trees[I];
            const auto Env = Field->Environment(Tree.RootM);
            if (!TestTrue(TEXT("树号唯一，避开水域、台地和洞口"), Tree.Id > (I ? Trees[I-1].Id : 0) &&
                Env.River == 0. && Env.Lake == 0. && FVector::Dist(Tree.RootM, Field->Landmarks().Plateau) > Config.PlateauRadiusM &&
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
        const auto Routes = Field->Routes();
        const auto* Wood = Routes.FindByPredicate([](const auto& R){ return R.Kind == EResourceRoute::Wood; });
        const auto* Copper = Routes.FindByPredicate([](const auto& R){ return R.Kind == EResourceRoute::Copper; });
        if (!TestTrue(TEXT("初林有两条独立可用的采集路线"), Routes.Num() == 2 && Wood && Copper &&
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

#endif
