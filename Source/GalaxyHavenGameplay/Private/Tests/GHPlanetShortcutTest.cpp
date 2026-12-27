#if WITH_DEV_AUTOMATION_TESTS

#include "Planet/GHHomeLayout.h"
#include "Galaxy/GalaxyMap.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHPlanetShortcutTest, "GalaxyHaven.Chart.Generation.Shortcut",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FGHPlanetShortcutTest::RunTest(const FString&)
{
    using namespace GH::Planet;
    using namespace GH::Inventory;
    // 银河种子 2026 下，专服对这四个尺度实际选中的候选。由布局还原洞轴，不固定世界坐标。
    struct FCase { int32 Diameter, Candidate; };
    for (const auto [Diameter, Candidate] : {FCase{200,0}, FCase{400,0}, FCase{500,1}, FCase{600,0}})
    {
        const bool bForest = Diameter != 200;
        const auto G = DescribePlanet(bForest ? TEXT("A1") : TEXT("H1"), Diameter,
            GH::Galaxy::Sample(2026, bForest ? "A1/surface" : "H1/surface"), Candidate,
            bForest ? TEXT("Forest") : TEXT("Home"));
        if (!G) return false;
        const auto Field = FHomeTerrain::Create(*G);
        FGHPlanetTemplateRow Config;
        FHomeLayout Layout;
        const auto Seed = GH::Galaxy::Sample(G->TerrainSeed, "candidate/" + std::to_string(G->Candidate));
        if (!TestTrue(TEXT("捷径与获选地表使用相同地标"), Field &&
            GH::Data::ReadPlanetTemplate(G->TemplateId, Config).IsEmpty() && Layout.Build(Seed, Field->Radius(), Config) &&
            Layout.Fingerprint(Field->Routes()) == Field->LandmarkCRC())) return false;

        const auto GridPoint = [](FVector P)
        {
            return FIntVector(FMath::RoundToInt(P.X), FMath::RoundToInt(P.Y), FMath::RoundToInt(P.Z));
        };
        // 只改一个固定矿物探针，两份样本的密度完全相同，材料摘要必须能单独拦截。
        const FIntVector Probe = GridPoint(Layout.Sites.Plateau - Layout.Sites.Plateau.GetSafeNormal() * 5.);
        auto Other = *Field;
        const float Solid = float(Field->Density(Probe));
        const TMap<FIntVector, float> Density{{Probe, Solid}};
        Other.ReplaceSnapshot(Density, {{Probe, Field->MaterialAt(Probe)}});
        const uint32 Before = Layout.SampleMaterials(Other);
        Other.ReplaceSnapshot(Density, {{Probe, Field->MaterialAt(Probe) == Stone ? Soil : Stone}});
        TestTrue(TEXT("保持几何时也能检出单个材料探针差异"), Solid < 0. && Other.Density(Probe) == Solid &&
            Before == Field->MaterialCRC() && Layout.SampleMaterials(Other) != Before);

        const auto Eye = [](const FHomeLayout::FOpening& Branch)
        {
            const FVector Stop = FromPointM(Branch.Axis.Last());
            return Stop - Stop.GetSafeNormal() * (Branch.Radius - 1.3);
        };
        const FVector A = Eye(Layout.Adit[0]), B = Eye(Layout.Adit[1]);
        const FVector Aim = (B - A).GetSafeNormal();
        const FVector Mid = (A + B) * .5;
        const FVector Pass = Layout.Sites.Pass;
        const auto Open = [&](FVector P) { return Field->Density(GridPoint(P)) > 0.; };
        if (!TestTrue(TEXT("原山口可通行，平硐两端是空气，中央岩壁封闭"),
            Open(Pass + Pass.GetSafeNormal() * 1.3) && Open(A) && Open(B) && !Open(Mid))) return false;
        const FVector Face = Mid - Aim * (.5 * Config.WallThicknessM);
        if (!TestTrue(TEXT("从岩壁一侧用默认隧道钻开捷径"), !Field->Apply(ETool::Tunnel, Face, Aim).IsEmpty())) return false;
        const int32 Steps = FMath::CeilToInt(FVector::Dist(A, B) * 2.);
        for (int32 I = 0; I <= Steps; ++I)
            if (!TestTrue(TEXT("洞内每半米轴线畅通"), Open(FMath::Lerp(A, B, double(I) / Steps)))) return false;
        TestTrue(TEXT("从另一侧回填后中心重新成为泥土"),
            !Field->Apply(ETool::Fill, Mid, -Aim).IsEmpty() && Field->Density(GridPoint(Mid)) < 0. &&
            Field->FillAt(GridPoint(Mid)) == Soil && Open(A) && Open(B));

        // 沿矿洞含铜一侧逐段提交真实切削，重复开挖同一位置不得再次计铜。
        int32 Copper = 0;
        TSet<FIntVector> Changed;
        for (const auto& Axis : Layout.Cave.Axis)
        {
            const FVector Wall = FromPointM(Axis) + Layout.Side * Layout.Cave.Radius;
            const auto Plan = Field->PlanBrush(ETool::Dig, Wall, Layout.Side, 0);
            if (!Plan.Amounts[CopperOre]) continue;
            if (!TestTrue(TEXT("洞壁开挖成功"), !Field->CommitBrush(Plan, Changed).IsEmpty())) return false;
            Copper += Plan.Amounts[CopperOre];
            TestEqual(TEXT("已挖位置不再产铜"), Field->PlanBrush(ETool::Dig, Wall, Layout.Side, 0).Amounts[CopperOre], 0);
        }
        AddInfo(FString::Printf(TEXT("diameter_m=%d candidate=%d mined_copper=%d"), Diameter, Candidate, Copper));
        TestTrue(TEXT("洞内实际开挖的铜矿达到模板下限"), Copper >= Config.MinCopper);
    }
    return !HasAnyErrors();
}

#endif
