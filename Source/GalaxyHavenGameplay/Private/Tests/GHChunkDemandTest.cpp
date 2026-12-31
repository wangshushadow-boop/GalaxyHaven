#include "Planet/GHChunkStreaming.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Shared/GHGrid.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHChunkDemandTest, "GalaxyHaven.Planet.ChunkDemand",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext |
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHChunkDemandTest::RunTest(const FString&)
{
    using namespace GH::Planet;
    const FIntVector Cell = GH::CellAt(FVector(-.1, 8., -8.), 8.);
    TestTrue(TEXT("负坐标向下取整，边界只属于一格"), Cell == FIntVector(-1, 1, -1));
    TArray<FIntVector> Cells;
    GH::VisitCells(Cell, Cell + FIntVector(1,1,1), [&](FIntVector Key) { Cells.Add(Key); });
    TestTrue(TEXT("闭区间按 X、Y、Z 顺序枚举"), Cells.Num() == 8 && Cells[0] == Cell &&
        Cells[1] == FIntVector(0,1,-1) && Cells[2] == FIntVector(-1,2,-1) && Cells[4] == FIntVector(-1,1,0));
    TMultiMap<FIntVector, FVector> Roots;
    Roots.Add(FIntVector(0,2,0), FVector(8.,0.,0.));
    TestTrue(TEXT("对角格参与查询，调用方决定是否含边界"),
        GH::AnyNeighbor(Roots, Cell, [](FVector P) { return P.SizeSquared() <= 64.; }) &&
        !GH::AnyNeighbor(Roots, Cell, [](FVector P) { return P.SizeSquared() < 64.; }));

    // 两个相邻块的中心。各自缓存六个相切的面邻块，前向预测只命中右侧中心块。
    constexpr int32 Half = FHomeTerrain::ChunkSize / 2;
    FGHStreamingRadii Radii;
    Radii.CacheM = Half;
    const FVector Left(Half), Right(3 * Half, Half, Half);
    const FChunkKey A(0, 0, 0), B(1, 0, 0), Far(-1, 0, 0);
    FChunkDemand First, Second, Both;
    if (!TestTrue(TEXT("收集相邻的观察者和预取方向"),
        First.AddObserver(Left, Radii) && Second.AddObserver(Right, Radii) &&
        Second.AddBox(FBox::BuildAABB(Right, FVector(1.)), 0., true))) return false;
    Both.Append(Second);
    Both.Append(First);
    const auto Order = Both.Ordered();
    if (!TestTrue(TEXT("同块只保留一份，前方优先，其他同分块按坐标排序"),
        Order.Num() == 12 && Order[0].Key == B && Order[1].Key == A && Order[2].Key == Far &&
        Order[0].Priority.requires_installation() && !Order[2].Priority.requires_installation())) return false;
    Radii.ActiveM = Half + 1;
    TestFalse(TEXT("拒绝非法半径"), Both.AddObserver(FVector(500.), Radii));
    TSet<FChunkKey> Current, Next;
    Both.Subscribe(TSet<FChunkKey>{Far}, Current);
    Second.Subscribe(Current, Next);
    return TestTrue(TEXT("拒绝后原有需求不变，跨区只续订仍在缓存圈内的块"),
        Both.Ordered().Num() == 12 && Current.Num() == 3 && Current.Contains(Far) &&
        Next.Num() == 2 && Next.Contains(A) && Next.Contains(B));
}

#endif
