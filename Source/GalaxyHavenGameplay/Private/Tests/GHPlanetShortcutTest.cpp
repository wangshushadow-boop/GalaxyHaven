#if WITH_DEV_AUTOMATION_TESTS

#include "Planet/GHHomeLayout.h"
#include "Planet/GHChunkStreaming.h"
#include "Planet/GHLandform.h"
#include "Planet/GHPlanetCatalog.h"
#include "Galaxy/GalaxyMap.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHPlanetShortcutTest, "GalaxyHaven.Chart.Generation.Shortcut",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FGHPlanetShortcutTest::RunTest(const FString&)
{
    using namespace GH::Planet;
    using namespace GH::Inventory;
    bool bHall = false, bBranch = false;
    // 按稳定序号重建首个可生成的候选。完整通行验收由专服现场执行。
    struct FCase { const TCHAR* Id; int32 Diameter; uint32 GalaxySeed = 2026; };
    const FCase Worlds[] = {{TEXT("H1"), 200}, {TEXT("A1"), 400}, {TEXT("A1"), 500}, {TEXT("A1"), 600},
        {TEXT("B1"), 400}, {TEXT("B1"), 500}, {TEXT("B1"), 600},
        {TEXT("B1"), 400, 3141}, {TEXT("B1"), 500, 3141}, {TEXT("B1"), 600, 3141}};
    for (const auto& [Id, Diameter, GalaxySeed] : Worlds)
    {
        const auto* Site = GetDefault<UGHPlanetCatalog>()->Find(Id);
        if (!Site) return false;
        const auto& Template = Site->Templates[0];
        const auto TerrainSeed = GH::Galaxy::Sample(GalaxySeed, std::string(TCHAR_TO_UTF8(Id)) + "/surface");
        FGHPlanetTemplateRow Config;
        if (!GH::Data::ReadPlanetTemplate(Template, Config).IsEmpty()) return false;
        TSharedPtr<FHomeTerrain> Field;
        int32 Candidate = 0;
        for (; Candidate < Config.CandidateLimit; ++Candidate)
        {
            const auto G = DescribePlanet(Id, Diameter, TerrainSeed, Candidate, Template);
            if (!G) return false;
            Field = FHomeTerrain::Create(*G);
            if (Field) break;
        }
        FHomeLayout Layout;
        const auto Seed = GH::Galaxy::Sample(TerrainSeed, "candidate/" + std::to_string(Candidate));
        if (!TestTrue(TEXT("捷径与候选地表使用相同地标"), Field &&
            Layout.Build(Seed, FLandform(Seed, Field->Radius(), Config), Config) &&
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

        bool bVariable = false;
        for (const auto& Section : Layout.Caves.Sections())
        {
            bVariable |= Section.Part == ECavePart::Main && Section.RadiusA != Section.RadiusB;
            bHall |= Section.Part == ECavePart::Chamber;
            bBranch |= Section.Part == ECavePart::Branch;
            for (double T : {0., .5, 1.})
            {
                const FVector Center = FMath::Lerp(Section.A(), Section.B(), T);
                const auto Point = GridPoint(Center);
                const auto Key = ChunkAt(Center);
                if (!Key) return false;
                const auto Samples = FChunkSamples::ForKey(*Key);
                if (!TestTrue(TEXT("每段轴心为空气，不出矿，所在块不会被裁掉"),
                    Field->Density(Point) > 0. && Field->MaterialAt(Point) == ResourceCount &&
                    Samples && Field->MayHaveSurface(*Samples))) return false;
                const auto Env = Field->Environment(Center);
                if (!TestTrue(TEXT("洞顶投影不被河湖侵蚀"), !Env.WaterBed())) return false;
            }
        }
        TestTrue(TEXT("主洞沿程变径"), bVariable);
        const auto Eye = [](FVector Floor) { return Floor + Floor.GetSafeNormal() * 1.3; };
        const FVector A = Eye(Layout.AditFloor[0]), B = Eye(Layout.AditFloor[1]);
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
        for (const auto& Section : Layout.Caves.Sections())
        {
            if (Section.Part != ECavePart::Main) continue;
            const FVector Side = Section.WallDirection();
            const FVector Wall = Section.B() + Side * Section.RadiusB;
            const auto Plan = Field->PlanBrush(ETool::Dig, Wall, Side, 0);
            if (!Plan.Amounts[CopperOre]) continue;
            if (!TestTrue(TEXT("洞壁开挖成功"), !Field->CommitBrush(Plan, Changed).IsEmpty())) return false;
            Copper += Plan.Amounts[CopperOre];
            TestEqual(TEXT("已挖位置不再产铜"), Field->PlanBrush(ETool::Dig, Wall, Side, 0).Amounts[CopperOre], 0);
        }
        AddInfo(FString::Printf(TEXT("id=%s galaxy=%u diameter_m=%d candidate=%d mined_copper=%d"), Id, GalaxySeed, Diameter, Candidate, Copper));
        TestTrue(TEXT("洞内实际开挖的铜矿达到模板下限"), Copper >= Config.MinCopper);
    }
    TestTrue(TEXT("固定样板覆盖洞厅和支洞"), bHall && bBranch);
    return !HasAnyErrors();
}

#endif
