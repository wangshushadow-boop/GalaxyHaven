#include "Building/GHWallCatalog.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Inventory/GHMaterials.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHWallCatalogTest, "GalaxyHaven.GameTools.WallCatalog",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext |
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHWallCatalogTest::RunTest(const FString&)
{
    using namespace GH::Building;
    using namespace GH::Inventory;
    const FString Default = TEXT("9001|On|StoneWall|石墙|Stone=Building.StoneWallCost");
    const FString Extra = TEXT("9091|On|StoneWall|砖石墙|Stone=3,Brick=2");
    TArray<FString> Rows{Extra, Default, TEXT("9092|Off|StoneWall|停用|Wood=10")};
    FGHWallCatalog Catalog;
    TestTrue(TEXT("无有效目录时拒绝未知行为"), !BuildWallCatalog(
        TArray<FString>{TEXT("9001|On|Tower|石墙|Stone=1")}, Catalog).IsEmpty() && !Catalog.Version);
    if (!TestTrue(TEXT("原子发布整批配方"), BuildWallCatalog(Rows, Catalog).IsEmpty() &&
        Catalog.Version && Catalog.Entries.Num() == 2 && Catalog.Entries[0].Id == DefaultStoneWall &&
        Catalog.Find(9091) && !Catalog.Find(9092))) return false;
    const int32 Version = Catalog.Version;
    TestTrue(TEXT("默认石墙沿用调试值，复合配方仅包含指定材料"),
        Catalog.Entries[0].Costs[Stone] == 1 && Catalog.Entries[1].Costs[Stone] == 3 &&
        Catalog.Entries[1].Costs[Brick] == 2 && Catalog.Entries[1].Costs[Wood] == 0);
    Rows.Swap(0, 1);
    Rows[1] = TEXT("9091|On|StoneWall|砖石墙|Brick=2,Stone=3");
    TestTrue(TEXT("配置与材料顺序不改变有效报价"),
        BuildWallCatalog(Rows, Catalog).IsEmpty() && Catalog.Version == Version && !Catalog.CaptureValues(nullptr));
    for (const TCHAR* Bad : {TEXT("9001|Off|StoneWall|重复|Stone=2"),
        TEXT("0|On|StoneWall|零编号|Stone=1"), TEXT("9002|On|Roof|未知行为|Stone=1"),
        TEXT("9002|On|StoneWall|零成本|Brick=0"), TEXT("9002|Off|StoneWall|未知材料|Mud=1"),
        TEXT("9002|On|StoneWall|溢出|Stone=999999999999999999999999"), TEXT("9002|On|StoneWall|越界|Wood=11"),
        TEXT("9002|On|StoneWall|错误调参|Brick=Building.StoneWallCost"),
        TEXT("9002|On|StoneWall|重复材料|Brick=2,Brick=1")})
    {
        Rows.Add(Bad);
        const FString Error = BuildWallCatalog(Rows, Catalog);
        TestTrue(Bad, Error.Contains(TEXT("GHWallSettings.Entries")) && Catalog.Version == Version &&
            Catalog.Entries.Num() == 2 && Catalog.Find(9091) && Catalog.Find(9091)->Costs[Brick] == 2);
        Rows.Pop();
    }
    TestTrue(TEXT("不能让默认配方与蓝图报价分离"),
        !BuildWallCatalog(TArray<FString>{TEXT("9001|On|StoneWall|石墙|Metal=5")}, Catalog).IsEmpty() &&
        !BuildWallCatalog(TArray<FString>{Extra}, Catalog).IsEmpty() && Catalog.Version == Version);
    Rows[1] = TEXT("9091|On|StoneWall|砖石墙|Brick=2048,Stone=3");
    TestTrue(TEXT("材料数量上界有效，改价更新版本"),
        BuildWallCatalog(Rows, Catalog).IsEmpty() && Catalog.Version != Version);
    return true;
}
#endif
