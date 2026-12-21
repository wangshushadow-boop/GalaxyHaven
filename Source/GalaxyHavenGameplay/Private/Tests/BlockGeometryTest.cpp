#include "Building/GHBlockGeometry.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHBlockGeometryTest, "GalaxyHaven.GameTools.BlockGeometry",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext |
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHBlockGeometryTest::RunTest(const FString&)
{
    using namespace GH::Building::Block;
    using GH::Building::Wall::FBoxPart;
    const auto FaceCount = [](TConstArrayView<uint8> Cells)
    {
        int32 Total = 0;
        VisitFaces(Cells, [&](const FBoxPart&, int32, int32, uint8, int32) { ++Total; });
        return Total;
    };

    TArray<uint8> Pair;
    Append(Pair, Index({0,0,0}), Wood);
    Append(Pair, Index({1,0,0}), Wood);
    const auto Parts = Boxes(Pair);
    TestTrue(TEXT("同材两格只剩一盒六面"), Parts.Num() == 1 &&
        Parts[0].Center.Equals(FVector(-10,20,10)) && Parts[0].Extent.Equals(FVector(10,20,10)) &&
        FaceCount(Pair) == 6);
    Pair.SetNum(Pair.Num() - Stride);
    Append(Pair, Index({1,0,0}), Stone);
    TestTrue(TEXT("木石接缝不露内面，碰撞可合并，外观需分色"), Boxes(Pair).Num() == 1 && FaceCount(Pair) == 10);

    Append(Pair, Index({2,0,0}), Iron);
    Append(Pair, Index({3,0,0}), Copper);
    TestTrue(TEXT("四种材质共用一盒且相邻面消隐"), Boxes(Pair).Num() == 1 && FaceCount(Pair) == 18);

    // 桥面跨 X 块边界，原点位于地基顶面。中间桥洞不能出现碰撞。
    TArray<uint8> Bridge;
    Append(Bridge, Index({-1,0,2}), Wood);
    Append(Bridge, Index({1,0,2}), Stone);
    for (int32 X = -1; X <= 1; ++X) Append(Bridge, Index({X,1,2}), Wood);
    const auto Before = Bridge;
    const auto Supports = Boxes(Bridge);
    int32 Visible = 0, StoneFaces = 0;
    VisitFaces(Bridge, [&](const FBoxPart& B, int32 Axis, int32, uint8 Material, int32)
    {
        const int32 Area = FMath::RoundToInt(B.Extent[(Axis+1)%3] * B.Extent[(Axis+2)%3] / 100.);
        Visible += Area;
        if (Material == Stone) StoneFaces += Area;
    });
    TestTrue(TEXT("五格桥去掉四对内面，石墩只有顶部被挡"), Visible == 22 && StoneFaces == 5);
    bool bCovered = true;
    for (int32 I = 0; I < SectionCells; ++I)
    {
        int32 Hits = 0;
        for (const auto& Bounds : Supports)
        {
            const FVector D = (Center(Coord(I)) - Bounds.Center).GetAbs();
            if (D.X < Bounds.Extent.X && D.Y < Bounds.Extent.Y && D.Z < Bounds.Extent.Z) ++Hits;
        }
        if (Hits != int32(Find(Bridge, I) != 0)) bCovered = false;
    }
    TestTrue(TEXT("每个实心格恰好覆盖一次，桥洞畅通且原始数据不变"), bCovered && Bridge == Before);

    TArray<uint8> Cube;
    for (int32 Y = 15; Y <= 16; ++Y)
    for (int32 Z = -1; Z <= 0; ++Z)
    for (int32 X = -1; X <= 0; ++X) Append(Cube, Index({X,Y,Z}), Wood);
    TestTrue(TEXT("八格分属八块，跨块消除内面"), Boxes(Cube).Num() == 8 && FaceCount(Cube) == 24);
    TSet<int32> Collision;
    const TSet<int32> Expected{0,1,2,4};
    TArray<uint8> Removed = Cube;
    Removed.RemoveAt(0,Stride);
    // 删除第一格 (-1,15,-1) 只影响 0、1、2、4 号块外观，碰撞只更新第 0 块。
    TestTrue(TEXT("跨三条分界线删除只刷新面邻，不影响对角块"),
        DirtyChunks(Cube,Removed,&Collision).Includes(Expected) && Collision.Num() == 1 && Collision.Contains(0) &&
        DirtyChunks(Removed,Cube).Num() == 4 && DirtyChunks(Cube,Cube).IsEmpty());
    TArray<uint8> Replaced = Cube;
    Replaced[Stride - 1] = Stone;
    TestTrue(TEXT("边界格换料保留邻块和碰撞"),
        DirtyChunks(Cube,Replaced,&Collision).Num() == 1 && Collision.IsEmpty());
    for (int32 C = 0; C < 8; ++C)
    {
        const TSet<int32> Mask{C};
        int32 VisibleInChunk = 0;
        VisitFaces(Cube, [&](const FBoxPart&, int32, int32, uint8, int32 Owner)
        {
            VisibleInChunk += Owner == C ? 1 : 100;
        }, &Mask);
        TestTrue(TEXT("仅导出指定块，保留未刷新邻块的遮挡"),
            VisibleInChunk == 3 && Boxes(Cube,&Mask).Num() == 1 && VisualTag(C) != VisualTag(C ^ 1));
    }
    TestTrue(TEXT("空集合不重建碰撞"), Boxes(Cube,&Collision).IsEmpty());
    Cube.Reset();
    for (int32 S = -3; S < 3; ++S)
        for (int32 I = 0; I < SectionCells; ++I) Append(Cube, SectionStart(S) + I, Stone);
    TestTrue(TEXT("完整六层合并到 24 盒和 56 面"), Boxes(Cube).Num() == 24 && FaceCount(Cube) == 56);
    const auto Reject = [&](const TArray<uint8>& Bad) { return Boxes(Bad).IsEmpty() && FaceCount(Bad) == 0; };
    TestTrue(TEXT("非法格不产生部分几何"), Reject({}) && Reject({0}) && Reject({0,64,0,128}) &&
        Reject({255,127}) && Reject({255,255}));
    return true;
}
#endif
