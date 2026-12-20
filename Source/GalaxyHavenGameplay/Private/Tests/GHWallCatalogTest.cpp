#include "Building/GHWallCatalog.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Data/GHDataTables.h"
#include "Data/GHJourneyRows.h"
#include "Inventory/GHMaterials.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHWallCatalogTest, "GalaxyHaven.GameTools.WallCatalog",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext |
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHWallCatalogTest::RunTest(const FString&)
{
    using namespace GH::Building;
    using namespace GH::Inventory;
    FWallRows Rows;
    if (auto Error = Rows.Read(); !Error.IsEmpty())
    {
        AddError(Error);
        return false;
    }
    if (!TestTrue(TEXT("加载测试墙体和费用表"),
        GH::Data::AppendFixture(TEXT("WallVariant/Walls"), Rows.Walls).IsEmpty() &&
        GH::Data::AppendFixture(TEXT("WallVariant/WallCosts"), Rows.Costs).IsEmpty() &&
        Rows.Walls.Num() == 2 && Rows.Costs.Num() == 3)) return false;

    auto Default = Rows.Walls[0];
    auto Cost = Rows.Costs[0];
    Default.Id = Cost.OwnerId = 9092;
    Default.Enabled = TEXT("Off");
    Cost.Material = TEXT("Wood");
    Cost.Quantity = TEXT("10");
    Rows.Walls.Add(Default);
    Rows.Costs.Add(Cost);

    FGHWallCatalog Catalog;
    Rows.Walls[0].Behavior = TEXT("Tower");
    TestTrue(TEXT("无有效目录时拒绝未知行为"), !BuildWallCatalog(Rows, Catalog).IsEmpty() && !Catalog.Version);
    Rows.Walls[0].Behavior = TEXT("StoneWall");
    if (!TestTrue(TEXT("原子发布整批配方"), BuildWallCatalog(Rows, Catalog).IsEmpty() &&
        Catalog.Version && Catalog.Entries.Num() == 2 && Catalog.Entries[0].Id == DefaultStoneWall &&
        Catalog.Find(9091) && !Catalog.Find(9092))) return false;
    const int32 Version = Catalog.Version;
    TestTrue(TEXT("默认石墙沿用调试值，复合配方仅包含指定材料"),
        Catalog.Entries[0].Costs[Stone] == 1 && Catalog.Entries[1].Costs[Stone] == 3 &&
        Catalog.Entries[1].Costs[Brick] == 2 && Catalog.Entries[1].Costs[Wood] == 0);
    Rows.Walls.Swap(0, 1);
    Rows.Costs.Swap(1, 2);
    TestTrue(TEXT("配置与材料顺序不改变有效报价"),
        BuildWallCatalog(Rows, Catalog).IsEmpty() && Catalog.Version == Version && !Catalog.CaptureValues(nullptr));

    const auto Invalid = [this, &Rows, &Catalog, Version](const TCHAR* Field, auto Change)
    {
        auto Copy = Rows;
        Change(Copy);
        const FString Error = BuildWallCatalog(Copy, Catalog);
        TestTrue(*FString::Printf(TEXT("拒绝无效字段 %s，旧目录不变。诊断 %s"), Field, *Error),
            Error.Contains(Field) && Error.Contains(TEXT("Id=")) && Catalog.Version == Version &&
            Catalog.Entries.Num() == 2 && Catalog.Find(9091) && Catalog.Find(9091)->Costs[Brick] == 2);
    };
    Invalid(TEXT("Id 非正或重复"), [](auto& R){ R.Walls.Last().Id = 9001; });
    Invalid(TEXT("Id 非正或重复"), [](auto& R){ R.Walls.Last().Id = 0; });
    Invalid(TEXT("Behavior"), [](auto& R){ R.Walls.Last().Behavior = TEXT("Roof"); });
    Invalid(TEXT("Quantity"), [](auto& R){ R.Costs.Last().Quantity = TEXT("0"); });
    Invalid(TEXT("Material 未知"), [](auto& R){ R.Costs.Last().Material = TEXT("Mud"); });
    Invalid(TEXT("Quantity"), [](auto& R){ R.Costs.Last().Quantity = TEXT("999999999999999999999999"); });
    Invalid(TEXT("Quantity"), [](auto& R){ R.Costs.Last().Quantity = TEXT("11"); });
    Invalid(TEXT("Quantity"), [](auto& R){ R.Costs.Last().Quantity = TEXT("Building.StoneWallCost"); });
    Invalid(TEXT("Material 重复"), [](auto& R){ R.Costs.Add(FGHMaterialCostRow(R.Costs.Last())); });
    Invalid(TEXT("OwnerId 未定义"), [](auto& R){ R.Costs.Last().OwnerId = 9999; });
    Invalid(TEXT("缺少材料"), [](auto& R){ R.Costs.Pop(); });
    Invalid(TEXT("蓝图"), [](auto& R){ R.Costs[0].Quantity = TEXT("5"); });
    Invalid(TEXT("默认石墙"), [](auto& R){ R.Walls[1].Enabled = TEXT("Off"); });
    for (auto& Material : Rows.Costs)
        if (Material.Material == TEXT("Brick")) Material.Quantity = TEXT("2048");
    TestTrue(TEXT("材料数量上界有效，改价更新版本"),
        BuildWallCatalog(Rows, Catalog).IsEmpty() && Catalog.Version != Version);
    return true;
}
#endif
