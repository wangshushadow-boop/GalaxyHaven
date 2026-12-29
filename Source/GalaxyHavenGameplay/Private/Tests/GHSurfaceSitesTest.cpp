#if WITH_DEV_AUTOMATION_TESTS

#include "Galaxy/GalaxyMap.h"
#include "Misc/AutomationTest.h"
#include "Planet/GHHomeScene.h"
#include "Planet/GHHomeTerrain.h"
#include "Planet/GHPlanetSpace.h"
#include <gametools/planet/path.hpp>
#include <vector>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHSurfaceSitesTest, "GalaxyHaven.Planet.SurfaceSites",
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHSurfaceSitesTest::RunTest(const FString&)
{
    using namespace GH::Planet;
    TestEqual(TEXT("用途和编号按十进制分隔"), SiteTicket(74, "rank", {0u, 6102u, MAX_uint32}),
        GH::Galaxy::Sample(74, "rank/0/6102/4294967295"));
    const auto Order = RankSites({{92, 0, 2.}, {7, 0, 2.}, {8, 0, 0.}});
    TestTrue(TEXT("返回稀疏编号，跳过零权"), Order && *Order == TArray<int32>{7, 92});
    TestFalse(TEXT("负编号无效"), RankSites({{-1, 1, 1.}}).IsSet());
    const FPlanetFrame Shifted{FVector(200., -350., 760.)};
    const FVector North = FVector::UpVector;
    const FVector Top = Shifted.ToWorld(North * 100.);
    const auto Tangent = Shifted.TangentDelta(Top, Shifted.ToWorld(FVector(1., 0., 1.)));
    TestTrue(TEXT("移动星心后坐标可逆，重力向内，切向位移仍为厘米"),
        Shifted.ToLocal(Top).Equals(North * 100.) && Shifted.GravityAt(Top).Equals(-North) &&
        Shifted.UpAt(Shifted.CenterCm).IsZero() && Tangent && Tangent->Equals(FVector(10000., 0., 0.), .001));
    TestFalse(TEXT("星球背面不能投影到当前切面"),
        Shifted.TangentDelta(Top, Shifted.ToWorld(-North)).IsSet());
    const auto Blocked = MeetsSpacing(North, {North * 2.}, 100., 1.);
    TestTrue(TEXT("过近和无效分开返回"), Blocked && !*Blocked &&
        !MeetsSpacing(North, {North, FVector::ZeroVector}, 100., 1.));

    for (bool bForest : {false, true})
    {
        const uint32 Seed = GH::Galaxy::Sample(2026, bForest ? "A1/surface" : "H1/surface");
        TSharedPtr<FHomeTerrain> Field, Copy;
        for (int32 I = 0; !Field; ++I)
        {
            const auto G = bForest ? DescribePlanet(TEXT("A1"), 500, Seed, I, TEXT("Forest")) :
                DescribePlanet(TEXT("H1"), 200, Seed, I, TEXT("Home"));
            if (!G) break;
            Field = FHomeTerrain::Create(*G);
            if (Field) Copy = FHomeTerrain::Create(*G);
        }
        if (!TestTrue(TEXT("同一获选地形可独立重建"), Field && Copy)) return false;
        const auto Sites = Field->BuildSurfaceSites();
        TestTrue(TEXT("取样不改变材料、路线和森林校验值"), Field->MaterialCRC() == Copy->MaterialCRC() &&
            Field->LandmarkCRC() == Copy->LandmarkCRC() && Field->EnvironmentCRC() == Copy->EnvironmentCRC());
        const auto Again = Copy->BuildSurfaceSites();
        if (!TestTrue(TEXT("统一四级球网"), Sites.Num() == 2562 && Again.Num() == Sites.Num())) return false;

        const auto Convert = [](TConstArrayView<FVector> Points)
        {
            std::vector<FPointM> Path;
            for (FVector P : Points) Path.push_back(ToPointM(P));
            return Path;
        };
        const auto Approach = Field->ApproachTrail();
        const auto& Landmarks = Field->Landmarks();
        if (!TestTrue(TEXT("探索主路从台地到山口"), Approach.Num() >= 2 && Approach[0] == Landmarks.Plateau &&
            Approach.Last() == Landmarks.Pass)) return false;
        TestTrue(TEXT("山口之后的洞口仍禁刷"), Field->IsReserved(Landmarks.Mouth));
        const auto Trail = Convert(Approach);
        std::vector<FPointM> Wood, Beyond;
        for (const auto& Route : Field->Routes())
        {
            const auto& Points = Route.PointsM;
            if (Route.Kind == EResourceRoute::Wood)
            {
                Wood = Convert(Points);
                TestTrue(TEXT("林区支路末端仍禁刷"), Points.Num() >= 2 && Field->IsReserved(Points.Last()));
            }
            else
            {
                const int32 Pass = Points.IndexOfByKey(Landmarks.Pass);
                const int32 Mouth = Points.IndexOfByKey(Landmarks.Mouth);
                if (!TestTrue(TEXT("矿路经过山口和洞口再转入地下"), Pass == Approach.Num() - 1 &&
                    Mouth > Pass && Mouth < Points.Num() - 1)) return false;
                Beyond = Convert({Points.GetData() + Pass, Mouth - Pass + 1});
                TestTrue(TEXT("山口后的地表路段仍禁刷"), Field->IsReserved((Points[Pass] + Points[Pass + 1]) * .5));
            }
        }
        if (!TestTrue(TEXT("仅初林包含采集路线"), bForest ? !Wood.empty() && !Beyond.empty() :
            Field->Routes().IsEmpty())) return false;

        bool bWoodCloser = false, bBeyondCloser = false;
        const double R = Field->Radius();
        double TotalArea = 0.;
        const auto Plateau = Landmarks.Plateau.GetSafeNormal();
        for (int32 I = 0; I < Sites.Num(); ++I)
        {
            const auto& Site = Sites[I];
            TotalArea += Site.AreaM2;
            if (!TestTrue(TEXT("同种子扰动和顺序一致"), Site.Id == I && Again[I].Id == I &&
                Site.AreaM2 > 0. && Site.AreaM2 == Again[I].AreaM2 &&
                Site.FootM == Again[I].FootM && Site.PlateauArcM == Again[I].PlateauArcM &&
                Site.ApproachArcM == Again[I].ApproachArcM && Site.ApproachUp == Again[I].ApproachUp)) return false;
            const FVector WorldCm = FPlanetFrame{}.ToWorld(Site.FootM);
            const FVector Up = FPlanetFrame{}.UpAt(WorldCm);
            if (!TestTrue(TEXT("脚点相对星心，以米计算地表半径和台地弧长"),
                FMath::Abs(Site.FootM.Size() - R - Field->SurfaceHeight(Up)) < .0011 &&
                FMath::Abs(Site.PlateauArcM - R * FMath::Acos(Up.Dot(Plateau))) < 1.e-7)) return false;
            const auto Hit = gametools::planet::closest_on_path(ToPointM(Up), Trail, R);
            if (!TestTrue(TEXT("弧长与最近方向仅按台地到山口的主路计算"), Hit &&
                FMath::Abs(Site.ApproachArcM - Hit->distance) < 1.e-7 && Site.ApproachUp.IsNormalized() &&
                Site.ApproachUp.Equals(FromPointM(Hit->closest), 1.e-7))) return false;
            if (!bForest || (bWoodCloser && bBeyondCloser)) continue;
            const auto Closer = [&](const std::vector<FPointM>& Path)
            {
                const auto Other = gametools::planet::closest_on_path(ToPointM(Up), Path, R);
                return Other && Other->distance + .1 < Site.ApproachArcM;
            };
            bWoodCloser = bWoodCloser || Closer(Wood);
            bBeyondCloser = bBeyondCloser || Closer(Beyond);
        }
        TestTrue(TEXT("巢位分摊面积覆盖整个基准球"), FMath::IsNearlyEqual(TotalArea, 4. * UE_DOUBLE_PI * R * R, 1.e-6));
        if (bForest) TestTrue(TEXT("覆盖林区支路或山口后段更近的样本"), bWoodCloser && bBeyondCloser);
    }
    return !HasAnyErrors();
}

#endif
