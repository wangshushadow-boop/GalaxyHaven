#include "Building/GHBlockMaterial.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Building/GHConstruction.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHBlockMaterialTest, "GalaxyHaven.GameTools.BlockMaterial",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext |
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHBlockMaterialTest::RunTest(const FString&)
{
    using namespace GH::Building::Block;
    TestTrue(TEXT("木墩两发打穿"), RemainingHP(Wood, MaxHP(Wood), 12) == 10 &&
        RemainingHP(Wood, 10, 12) == 0);
    int32 HP = MaxHP(Stone);
    for (int32 Hit = 1; Hit <= 5; ++Hit)
    {
        HP = RemainingHP(Stone, HP, 12);
        TestEqual(TEXT("石墩每发损失六点"), HP, 30 - 6 * Hit);
    }
    TestTrue(TEXT("抵消和过量伤害"), RemainingHP(Stone, 15, 0) == 15 &&
        RemainingHP(Stone, 15, 6) == 15 && RemainingHP(Wood, 1, MAX_int32) == 0);
    TestTrue(TEXT("非法材料、耐久和负伤害"), RemainingHP(0, 1, 1) == -1 &&
        RemainingHP(255, 1, 1) == -1 && RemainingHP(Wood, 0, 1) == -1 &&
        RemainingHP(Wood, 21, 1) == -1 && RemainingHP(Stone, 30, -1) == -1);

    FGHPartSpec Cube;
    Cube.Shape = EGHShape::Cube;
    Cube.Material = Iron;
    GH::Building::FConstructionCost Ores;
    if (!TestTrue(TEXT("铁矿方块使用零件配方"),Ores.AddModule(Cube))) return false;
    Cube.Material = Copper;
    TestTrue(TEXT("分开扣除不同材质的成品"), MaxHP(Iron) == MaxHP(Stone) &&
        Ores.AddModule(Cube) && Ores.Required(GH::Stock::Index(Iron,Cube.Shape)) == 1 &&
        Ores.Required(GH::Stock::Index(Copper,Cube.Shape)) == 1 &&
        !Ores.Required(GH::Stock::Index(Wood,Cube.Shape)));
    return true;
}
#endif
