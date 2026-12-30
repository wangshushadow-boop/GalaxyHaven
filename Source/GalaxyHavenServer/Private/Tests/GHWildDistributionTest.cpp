#include "AI/GHWildDistribution.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Combat/GHMonsterCatalog.h"
#include "Misc/AutomationTest.h"
#include "Planet/GHHomeTerrain.h"
#include "Planet/GHPlanetCatalog.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHWildDistributionTest, "GalaxyHaven.Server.WildDistribution",
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHWildDistributionTest::RunTest(const FString&)
{
    using namespace GH::AI;
    using namespace GH::Planet;
    constexpr uint32 Seed = 2026;
    const int32 Species[] = {6101, 6102};
    FGHMonsterCatalog Catalog;
    for (int32 Id : Species)
    {
        auto& Wolf = Catalog.Entries.AddDefaulted_GetRef();
        Wolf.Id = Id;
        Wolf.Site = EGHMonsterSite::Field;
        Wolf.OpenWeight = Wolf.GroveWeight = Wolf.BankWeight = Wolf.HighlandWeight = 1;
    }

    // 在一颗真实家园上逐点穷举初始树根，独立核对分桶结果和互斥分类。
    {
        const auto Generation = DescribePlanet(TEXT("H1"), 200, Seed, 0, TEXT("Home"));
        if (!TestTrue(TEXT("家园描述有效"), Generation.IsSet())) return false;
        const auto Field = FHomeTerrain::Create(*Generation);
        if (!TestTrue(TEXT("家园有初始树木"), Field && !Field->Trees().IsEmpty())) return false;
        const auto Samples = Field->BuildSurfaceSites();
        FHabitatStats Stats;
        const auto Eligible = BuildHabitats(*Field, Samples, &Stats);
        int32 Reserved = 0, Water = 0, Steep = 0, Land = 0, Grove = 0;
        double MinSuitability = 1., MaxSuitability = 0.;
        for (const auto& Sample : Samples)
        {
            const FVector P = Sample.FootM;
            if (Field->IsReserved(P)) { ++Reserved; continue; }
            const auto Env = Field->Environment(P);
            if (Env.River > 0. || Env.Lake > 0.) { ++Water; continue; }
            if (FieldSupport(*Field, P) < .88) { ++Steep; continue; }
            const bool NearRoot = Field->Trees().ContainsByPredicate(
                [P](const FTree& Tree) { return FVector::Dist(P, Tree.RootM) <= 8.; });
            const auto Expected = Env.Bank > 0. ? EHabitat::Bank : P.Size() >= Field->Radius() + 5. ?
                EHabitat::Highland : NearRoot ? EHabitat::Grove : EHabitat::Open;
            if (!Eligible.IsValidIndex(Land) || Eligible[Land].Surface.Id != Sample.Id || Eligible[Land].Habitat != Expected)
            {
                AddError(FString::Printf(TEXT("地表候选 %d 筛选或栖息地分类错误"), Sample.Id));
                return false;
            }
            MinSuitability = FMath::Min(MinSuitability, Eligible[Land].Suitability);
            MaxSuitability = FMath::Max(MaxSuitability, Eligible[Land].Suitability);
            ++Land;
            if (Expected == EHabitat::Grove) ++Grove;
        }
        TestTrue(TEXT("保留区、河湖床和陡坡各计一次，林地按初始树根识别"), Reserved > 0 && Water > 0 && Steep > 0 && Grove > 0 &&
            Stats.Reserved == Reserved && Stats.Water == Water && Stats.Steep == Steep && Land == Eligible.Num());
        TestTrue(TEXT("不同地貌的巢位适宜度有差异且保留低分候选"),
            .5 <= MinSuitability && MinSuitability < MaxSuitability && MaxSuitability <= 1.);
    }

    const int32 Repeated[] = {6101, 6101}, Descending[] = {6102, 6101};
    TestTrue(TEXT("拒绝非法数量和未排序、重复或空物种目录"), !MakePopulation(Seed, {0, 20}, Species) &&
        !MakePopulation(Seed, {30, 20}, Species) && !MakePopulation(Seed, {1, 65}, Species) &&
        !MakePopulation(Seed, {1, 1}, {}) && !MakePopulation(Seed, {1, 1}, Repeated) &&
        !MakePopulation(Seed, {1, 1}, Descending));

    const auto Initial = MakePopulation(Seed, {20, 30}, Species);
    const auto Rebuilt = MakePopulation(Seed, {20, 30}, Species);
    TestTrue(TEXT("同场景重复建群的初始数量与首物种相同"), Initial && Rebuilt &&
        Initial->Count >= 20 && Initial->Count <= 30 && Initial->Count == Rebuilt->Count &&
        Initial->FirstSpecies == Rebuilt->FirstSpecies);

    // 赤道上相邻两点相距约 19.6 米，球网编号故意留空档。
    TArray<FWildSite> Sites;
    for (int32 I = 0; I < 64; ++I)
    {
        const double Angle = 2. * UE_DOUBLE_PI * I / 64.;
        const FVector P = 200. * FVector(FMath::Cos(Angle), FMath::Sin(Angle), 0.);
        Sites.Add({{3 * I + 1, P, I < 5 ? 30. : 60., I == 0 ? 10. : 20., P.GetSafeNormal(), 1.},
            EHabitat::Open, 1.});
    }
    FPlacementBatch Base;
    Base.Count = 24;
    Base.RadiusM = 200.;
    Base.DetectionCm = 1000.;
    Base.Orders = BuildOrders(Sites, Catalog, Species, Seed, 0);
    if (!TestTrue(TEXT("为两个物种分别排序"), Base.Orders && Base.Orders->ByMonster.Num() == 2)) return false;
    auto Shuffled = Sites;
    Shuffled.Swap(0, 63);
    const auto Again = BuildOrders(Shuffled, Catalog, Descending, Seed, 0);
    const auto Retry = BuildOrders(Sites, Catalog, Species, Seed, 1);
    if (!TestTrue(TEXT("同种子下一轮可重新选点"), Again && Retry)) return false;
    for (int32 Id : Species)
    {
        const auto& A = Base.Orders->ByMonster.FindChecked(Id);
        const auto& B = Again->ByMonster.FindChecked(Id);
        if (!TestTrue(TEXT("保留全部候选，换轮改变排名"), A.Num() == Sites.Num() && B.Num() == A.Num() &&
            A != Retry->ByMonster.FindChecked(Id))) return false;
        for (int32 I = 0; I < A.Num(); ++I)
            if (!TestTrue(TEXT("重排候选与物种不改变排序后的原编号"), Sites.IsValidIndex(A[I]) &&
                Shuffled.IsValidIndex(B[I]) && Sites[A[I]].Surface.Id == Shuffled[B[I]].Surface.Id)) return false;
    }
    Shuffled[0].Surface.Id = Shuffled[1].Surface.Id;
    const int32 Unknown[] = {9999};
    TestTrue(TEXT("编号冲突或物种缺失不发布部分排名"),
        !BuildOrders(Shuffled, Catalog, Species, Seed, 0) && !BuildOrders(Sites, Catalog, Unknown, Seed, 0));
    auto Invalid = Sites;
    Invalid[0].Surface.AreaM2 = 0.;
    Invalid[1].Suitability = 1.5;
    TestTrue(TEXT("拒绝无面积或适宜度越界的候选"),
        !BuildOrders({Invalid[0]}, Catalog, Species, Seed, 0) && !BuildOrders({Invalid[1]}, Catalog, Species, Seed, 0));

    const auto Visible = [](const FSurfaceSite&) { return true; };
    for (const auto* Id : {TEXT("A2"), TEXT("B1")})
    {
        const auto* Planet = GetDefault<UGHPlanetCatalog>()->Find(Id);
        if (!TestNotNull(TEXT("单物种星球已登记"), Planet)) return false;
        const auto Local = Catalog.ResolveWildMonsterIds(Planet->WildMonsterIds);
        const auto Spec = MakePopulation(Seed, {20, 30}, Local);
        auto Batch = Base;
        Batch.Orders = BuildOrders(Sites, Catalog, Local, Seed, 0);
        if (!TestTrue(TEXT("单物种可独立建群和选巢"), Local.Num() == 1 && Spec && Spec->FirstSpecies == 0 &&
            Batch.Orders && Batch.Orders->ByMonster.Num() == 1 && SelectSite(Batch, Local[0], 0, {}, Visible))) return false;
    }
    struct FCountCase { int32 Count, Quota; };
    const FCountCase Cases[] = {{1, 1}, {20, 3}, {24, 4}, {30, 5}, {64, 5}};
    for (const auto& C : Cases)
    {
        const auto Spec = MakePopulation(Seed, {C.Count, C.Count}, Species);
        auto Batch = Base;
        Batch.Count = C.Count;
        if (!TestTrue(TEXT("固定数量、首物种与外围名额有效"), Spec && Spec->Count == C.Count &&
            Spec->FirstSpecies >= 0 && Spec->FirstSpecies < 2 && Batch.Quota() == C.Quota)) return false;
        TArray<FVector> Occupied;
        int32 Numbers[2] = {};
        for (int32 Slot = 0; Slot < Batch.Count; ++Slot)
        {
            const int32 Kind = (Spec->FirstSpecies + Slot) % 2;
            const auto Choice = SelectSite(Batch, Species[Kind], Slot, Occupied, Visible);
            if (!TestTrue(TEXT("首槽选主路，名额内优先外围"), Choice && Choice->bTrail == (Slot == 0) &&
                (Slot >= C.Quota || FPopulationRules::InRing(Choice->Site)))) return false;
            Occupied.Add(Choice->Site.FootM.GetSafeNormal());
            ++Numbers[Kind];
        }
        const auto& S = Batch.Stats;
        TestTrue(TEXT("两种狼均衡，间距筛选只影响天然排名"), S.Selected == Batch.Count &&
            S.Priority == C.Quota && S.TrailChecks == 1 &&
            FMath::Abs(Numbers[0] - Numbers[1]) <= 1 && (C.Count == 1 || S.Spacing > 0));
    }

    {
        auto Empty = Base;
        Empty.Orders = BuildOrders({}, Catalog, Species, Seed, 0);
        const auto& S = Empty.Stats;
        TestTrue(TEXT("合法空候选不会被记为输入错误"), !SelectSite(Empty, 6101, 0, {}, Visible) &&
            !S.Invalid && !S.Selected);
    }

    // 固定顺序为全图、外围、靠路。首槽优先选可见主路，其次取排名最高的外围巢。
    auto Ordered = Base;
    TArray<int32> FixedOrder;
    for (int32 I = 0; I < 24; ++I)
    {
        auto& Site = Ordered.Orders->Sites[I].Surface;
        Site.PlateauArcM = I < 12 ? 46. : 45.;
        Site.ApproachArcM = I < 18 ? 11. : 10.;
        FixedOrder.Add(I);
    }
    for (int32 Id : Species) Ordered.Orders->ByMonster.FindChecked(Id) = FixedOrder;
    {
        auto Batch = Ordered;
        const auto& S = Batch.Stats;
        const auto& Land = Batch.Orders->Sites;
        const auto Second = [&](const FSurfaceSite& Site) { return Site.Id == Land[19].Surface.Id; };
        const auto Choice = SelectSite(Batch, 6101, 0, {}, Second);
        TestTrue(TEXT("主路首点遮挡时优先可见次点"), Choice && Choice->bTrail &&
            Choice->Site.Id == Land[19].Surface.Id && S.TrailChecks == 2 && S.Selected == 1);
    }
    {
        auto Batch = Ordered;
        const auto& S = Batch.Stats;
        const auto Hidden = [](const FSurfaceSite&) { return false; };
        const auto Choice = SelectSite(Batch, 6101, 0, {}, Hidden);
        TestTrue(TEXT("四次视线均不通时保留首个合法外围点"), Choice && !Choice->bTrail &&
            Choice->Site.Id == Batch.Orders->Sites[12].Surface.Id && S.TrailChecks == 4 && S.Selected == 1);
    }
    {
        auto Batch = Ordered;
        const auto& S = Batch.Stats;
        auto& Land = Batch.Orders->Sites;
        Land[1].Surface.FootM = Land[0].Surface.FootM + FVector(0., 1., 0.);
        const FVector Occupied[] = {Land[1].Surface.FootM.GetSafeNormal()};
        const auto Other = SelectSite(Batch, 6101, 6, Occupied, Visible);
        TestTrue(TEXT("过近的点均不占位"), Other && Other->Site.Id == Land[2].Surface.Id &&
            S.Spacing == 2 && S.Selected == 1);
        Batch.RadiusM = 0.;
        TestTrue(TEXT("无效间距、缺失物种和槽号越界不占位"),
            !SelectSite(Batch, 6101, 0, {}, Visible) && !SelectSite(Batch, 9999, 1, {}, Visible) &&
            !SelectSite(Batch, 6102, Batch.Count, {}, Visible) && !SelectSite(Batch, 6101, -1, {}, Visible) &&
            S.Invalid == 4 && S.Selected == 1);
    }
    {
        auto Batch = Ordered;
        for (int32 I = 13; I < 24; ++I) Batch.Orders->Sites[I].Surface.PlateauArcM = 29.;
        const FVector First[] = {Batch.Orders->Sites[12].Surface.FootM.GetSafeNormal()};
        const auto Ring = SelectSite(Batch, 6101, 0, {}, Visible);
        const auto Global = SelectSite(Batch, 6102, 1, First, Visible);
        TestTrue(TEXT("发现距离外先选唯一外围，外围不足再转全图"), Ring && !Ring->bTrail &&
            FPopulationRules::InRing(Ring->Site) && Global && !FPopulationRules::InRing(Global->Site) &&
            !Batch.Stats.TrailChecks && Batch.Stats.Priority == 1);
    }

    // 等距四点各代表一类，在相同票号下仅调整一种狼的高地偏好。
    {
        const EHabitat Habitats[] = {EHabitat::Open, EHabitat::Grove, EHabitat::Bank, EHabitat::Highland};
        TArray<FWildSite> Choices;
        for (int32 I = 0; I < 4; ++I) Choices.Add({Sites[I * 16].Surface, Habitats[I], 1.});
        auto Example = Catalog.Entries[0];
        Example.GroveWeight = 2;
        Example.BankWeight = 3;
        Example.HighlandWeight = 4;
        for (int32 I = 0; I < 4; ++I)
            TestEqual(TEXT("每类只取对应列"), WeightFor(Habitats[I], Example), double(I + 1));
        auto Biased = Catalog;
        Biased.Entries[0].HighlandWeight = 5;
        // 高地面积十倍、适宜度减半，与物种高地偏好提高五倍使用完全相同的抽样权重。
        auto Terrain = Choices;
        Terrain[3].Surface.AreaM2 = 10.;
        Terrain[3].Suitability = .5;
        auto Banned = Catalog;
        Banned.Entries[0].HighlandWeight = 0;
        const auto Filtered = BuildOrders(Terrain, Banned, Species, Seed, 0);
        TestTrue(TEXT("面积和适宜度不能恢复零权重巢位"), Filtered &&
            !Filtered->ByMonster.FindChecked(6101).Contains(3) && Filtered->ByMonster.FindChecked(6102).Contains(3));
        constexpr int32 Trials = 1024;
        int32 Equal[4] = {}, Highland = 0;
        for (int32 Round = 0; Round < Trials; ++Round)
        {
            const auto A = BuildOrders(Choices, Catalog, Species, Seed, Round);
            const auto B = BuildOrders(Choices, Biased, Species, Seed, Round);
            const auto C = BuildOrders(Terrain, Catalog, Species, Seed, Round);
            if (!A || !B || !C || B->ByMonster.FindChecked(6101) != C->ByMonster.FindChecked(6101) ||
                A->ByMonster.FindChecked(6102) != B->ByMonster.FindChecked(6102) ||
                A->ByMonster.FindChecked(6101).Num() != 4 || B->ByMonster.FindChecked(6101).Num() != 4)
            {
                AddError(TEXT("面积、适宜度与物种偏好应按乘积排序，物种间相互独立"));
                return false;
            }
            ++Equal[A->ByMonster.FindChecked(6101)[0]];
            if (B->ByMonster.FindChecked(6101)[0] == 3) ++Highland;
        }
        AddInfo(FString::Printf(TEXT("等权四类首选次数 %d/%d/%d/%d，高地提权后 %d，共 %d 轮"),
            Equal[0], Equal[1], Equal[2], Equal[3], Highland, Trials));
        for (int32 Hits : Equal)
            TestTrue(TEXT("等权各类首选率接近四分之一"), FMath::Abs(Hits - Trials / 4) < Trials / 16);
        TestTrue(TEXT("高地权重调至 5 后首选率接近八分之五"), FMath::Abs(Highland - 5 * Trials / 8) < Trials / 16);
    }
    return !HasAnyErrors();
}
#endif
