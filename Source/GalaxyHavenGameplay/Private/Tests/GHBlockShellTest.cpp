#include "Building/GHBlockGrid.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Building/GHBlockMaterial.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHBlockShellTest, "GalaxyHaven.GameTools.BlockShell",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext |
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHBlockShellTest::RunTest(const FString&)
{
    using namespace GH::Building::Block;
    TArray<int64> Area;
    const FIntVector Origin(0,4,0);
    TestTrue(TEXT("球心、边界和非整格半径均以厘米判定"),
        ShellArea(Origin,0.,Area) && Area == TArray<int64>{Index(Origin)} &&
        ShellArea(Origin,19.9,Area) && Area.Num() == 1 &&
        ShellArea(Origin,20.,Area) && Area.Num() == 7 &&
        ShellArea(Origin,28.,Area) && Area.Num() == 7 &&
        ShellArea(Origin,29.,Area) && Area.Num() == 19 &&
        ShellArea(Origin,80.,Area) && Area.Num() == 257);
    TestTrue(TEXT("角落裁剪，不波及相邻地基，非法输入不改旧结果"),
        ShellArea({-10,0,-10},20.,Area) && Area.Num() == 5 &&
        !ShellArea(Origin,-1.,Area) && !ShellArea({10,0,0},20.,Area) &&
        Area == TArray<int64>{Index({-10,-1,-10}),0,1,Width,Width*Width});

    // 跨 X=0 分块线的 5×3 墙，中列为木，左侧一格为石。重复报告同一格只扣一次。
    TArray<uint8> Wall, Hits;
    const int64 Rock = Index({-1,1,0});
    const int64 Outside = Index({2,2,0});
    for (int32 Y = 0; Y < 3; ++Y)
    for (int32 X = -2; X <= 2; ++X)
    {
        const int64 I = Index({X,Y,0});
        const uint8 M = I == Rock ? Stone : Wood;
        Append(Wall,I,M);
        if (!X || I == Rock) Append(Hits,I,M);
    }
    Append(Hits,Index({0,1,0}),Wood);
    TArray<GH::Building::Block::FChange> Changes;
    TArray<TArray<uint8>> Pieces;
    TMap<int64,int32> Scars;
    Scars.Add(Outside,5);
    const auto Initial = Wall;
    if (!TestTrue(TEXT("首炮只写伤痕，木石分别减免，未命中格保留旧伤"),
        PlanShell(Wall,Hits,12,Scars,Changes,Pieces) && Wall == Initial &&
        Changes.IsEmpty() && Pieces.IsEmpty() && Scars.Num() == 5 &&
        Scars.FindRef(Rock) == 24 && Scars.FindRef(Outside) == 5 &&
        Scars.FindRef(Index({0,1,0})) == 10)) return false;
    if (!TestTrue(TEXT("次炮清掉中列，余墙分为两个六格连通片并保留石格新伤"),
        PlanShell(Wall,Hits,12,Scars,Changes,Pieces) && Wall == Initial &&
        Scars.Num() == 2 && Scars.FindRef(Rock) == 18 && Scars.FindRef(Outside) == 5 &&
        Changes.Num() == 3 && Pieces.Num() == 2 && Pieces[0].Num() == 6 * Stride && Pieces[1].Num() == 6 * Stride &&
        Valid(Pieces[0]) && Valid(Pieces[1]) && Find(Pieces[0],Rock) == Stone &&
        Find(Pieces[1],Outside) == Wood)) return false;
    for (int32 Y = 0; Y < 3; ++Y)
        TestTrue(TEXT("清格按格号升序"), Changes[Y].Index == Index({0,Y,0}) &&
            Changes[Y].Before == Wood && !Changes[Y].After);
    GH::Inventory::FAmounts Cost{};
    TestTrue(TEXT("炮击不消耗建材"), PlanCost(ETool::Shell,Changes,Cost) && Cost == GH::Inventory::FAmounts{});

    const auto Saved = Pieces;
    TArray<uint8> Forged = Hits;
    Append(Forged,Rock,Wood);
    TestTrue(TEXT("伪造材料或无效威力不泄漏部分结果"),
        !PlanShell(Wall,Forged,12,Scars,Changes,Pieces) && !PlanShell(Wall,Hits,0,Scars,Changes,Pieces) &&
        Changes.Num() == 3 && Pieces == Saved && Scars.Num() == 2 &&
        Scars.FindRef(Rock) == 18 && Scars.FindRef(Outside) == 5);
    Scars.Add(Rock,30);
    TestTrue(TEXT("非法旧伤整批拒绝"), !PlanShell(Wall,Hits,50,Scars,Changes,Pieces) &&
        Scars.FindRef(Rock) == 30 && Changes.Num() == 3 && Pieces == Saved);
    Scars.Add(Rock,18);
    TestTrue(TEXT("整墙清空无残留伤痕和空片"), PlanShell(Wall,Wall,50,Scars,Changes,Pieces) &&
        Changes.Num() == 15 && Pieces.IsEmpty() && Scars.IsEmpty() && Wall == Initial);
    return true;
}
#endif
