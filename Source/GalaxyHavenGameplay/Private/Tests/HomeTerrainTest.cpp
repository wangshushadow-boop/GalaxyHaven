#include "Planet/GHHomeTerrain.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

static TSharedPtr<GH::Planet::FHomeTerrain> MakeTestHome(uint32 Seed)
{
    const auto G = GH::Planet::DescribePlanet(TEXT("H1"), 200, Seed, 0, TEXT("Home"));
    if (!G) return {};
    return GH::Planet::FHomeTerrain::Create(*G);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHBrushTest, "GalaxyHaven.Chart.Terrain",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FGHBrushTest::RunTest(const FString&)
{
    using namespace GH::Planet;
    const auto ServerField = MakeTestHome(2026);
    const auto ClientField = MakeTestHome(2026);
    if (!ServerField || !ClientField) return false;
    auto& Field = *ServerField;
    const FVector Along = FVector::ForwardVector;
    const FVector Seam(-24, 0, 0);
    const FIntVector Center(Seam);
    const auto Before = Field.Density(Center);
    TestTrue(TEXT("默认球刷半径 1.5 米，钻头 2 米"),FTerrainBrush(ETool::Dig).RadiusM() == 1.5 &&
        FTerrainBrush(ETool::Fill).RadiusM() == 1.5 && FTerrainBrush(ETool::Tunnel).RadiusM() == 2.);
    TestTrue(TEXT("钻机最大 2.5 米，拒绝超限、过小及未知工具"),
        FTerrainBrush(ETool::Tunnel,5).IsValid() && !FTerrainBrush(ETool::Tunnel,6).IsValid() &&
        !FTerrainBrush(ETool::Fill,1).IsValid() && !FTerrainBrush(ETool(255),3).IsValid());
    TestTrue(TEXT("越界施工不产生采样或改动"),
        Field.Apply(FTerrainBrush(ETool::Dig,7), Seam, Along).IsEmpty() && Field.GetChanges().IsEmpty());
    const auto Small = Field.PlanBrush(FTerrainBrush(ETool::Dig,2),Seam,Along,0);
    const auto Large = Field.PlanBrush(FTerrainBrush(ETool::Dig,6),Seam,Along,0);
    const FIntVector Edge = Center + FIntVector(0,0,2);
    TestTrue(TEXT("半径控制实际挖除范围，预计算不修改现场"),!Small.Cut.Contains(Edge) && Large.Cut.Contains(Edge) &&
        Large.Cut.Num() > Small.Cut.Num() && Field.GetChanges().IsEmpty());
    TestTrue(TEXT("无方向的隧道不修改数据"), Field.Apply(ETool::Tunnel, Seam, FVector::ZeroVector).IsEmpty() &&
        Field.Density(Center) == Before);
    TSet<FIntVector> Changed;
    const auto Dirty = Field.Apply(ETool::Dig, Seam, Along, &Changed);
    auto& Client = *ClientField;
    TMap<FIntVector, float> Delta;
    for (const auto& P : Changed) Delta.Add(P, Field.GetChanges().FindChecked(P));
    const auto ClientDirty = Client.ApplyDelta(Delta);
    TestTrue(TEXT("跨负坐标边界的同步结果一致"), ClientDirty.Num() == Dirty.Num() &&
        Client.GetChanges().OrderIndependentCompareEqual(Field.GetChanges()) &&
        ClientDirty.Contains(FIntVector(-2,-1,-1)) && ClientDirty.Contains(FIntVector(-1,0,0)));
    TestTrue(TEXT("负坐标交点同时刷新八块"), Dirty.Num() == 8 &&
        Dirty.Contains(FIntVector(-2,-1,-1)) && Dirty.Contains(FIntVector(-1,0,0)));
    TestTrue(TEXT("深层岩石可以挖空"), Field.Density(Center) > 0);
    TestTrue(TEXT("不重复重建同一笔刷"), Field.Apply(ETool::Dig, Seam, Along).IsEmpty());
    TestTrue(TEXT("挖掘后能填回"), !Field.Apply(ETool::Fill, Seam, Along).IsEmpty() && Field.Density(Center) < 0);

    // 跨过多个区块贯通山体。中心和上下各一米均需要留出角色通行空间。
    for (int32 X = -120; X < 120; X += 5)
        Field.Apply(ETool::Tunnel, FVector(X, 24, 0), Along);
    for (int32 X = -120; X <= 120; ++X)
    for (int32 Z = -1; Z <= 1; ++Z)
    {
        if (!TestTrue(TEXT("全段连通"), Field.Density(FIntVector(X, 24, Z)) > 0)) return false;
    }
    TestTrue(TEXT("隧道外侧保留岩壁"), Field.Density(FIntVector(0, 24, 4)) < 0);
    TestTrue(TEXT("再次进入会重建深层区块"), Field.Chunks().Contains(FIntVector(0, 0, 0)));
    return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHMaterialTest, "GalaxyHaven.Chart.Materials",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FGHMaterialTest::RunTest(const FString&)
{
    using namespace GH::Inventory;
    using namespace GH::Planet;
    const auto ServerField = MakeTestHome(2026);
    const auto ClientField = MakeTestHome(2026);
    const auto OtherField = MakeTestHome(3141);
    if (!ServerField || !ClientField || !OtherField) return false;
    auto& Field = *ServerField;
    auto& Client = *ClientField;
    const auto& Other = *OtherField;
    FIntVector Ore(0);
    bool bIron = false, bCopper = false, bDifferent = false;
    for (int32 X = -50; X < 50; ++X)
    for (int32 Y = -20; Y < 20; ++Y)
    {
        const FIntVector P(X,Y,0);
        const auto Material = Field.MaterialAt(P);
        if (!TestEqual(TEXT("同种子矿层一致"), int32(Material), int32(Client.MaterialAt(P)))) return false;
        if (Material == IronOre) { Ore = P; bIron = true; }
        bCopper |= Material == CopperOre;
        bDifferent |= Material != Other.MaterialAt(P);
    }
    TestTrue(TEXT("不同种子产生不同铁矿和铜矿分布"), bIron && bCopper && bDifferent);
    const auto Dig = Field.PlanBrush(ETool::Dig, FVector(Ore), FVector::ZeroVector, 0);
    TestTrue(TEXT("试算不修改矿层"), Dig.Amounts[IronOre] > 0 && Field.GetChanges().IsEmpty());
    TSet<FIntVector> Changed;
    Field.CommitBrush(Dig, Changed);
    TestTrue(TEXT("重复挖空处不会重复入库"),
        Field.PlanBrush(ETool::Dig, FVector(Ore), FVector::ZeroVector, 0).Cut.IsEmpty());
    const auto Fill = Field.PlanBrush(ETool::Fill, FVector(Ore), FVector::ZeroVector, 3);
    TestTrue(TEXT("泥土用完后扣除石材"), Fill.Amounts[Soil] == -3 && Fill.Amounts[Stone] < 0);
    Field.CommitBrush(Fill, Changed);
    Client.ReplaceSnapshot(Field.GetChanges(), Fill.Filled);
    const auto Again = Client.PlanBrush(ETool::Dig, FVector(Ore), FVector::ZeroVector, 0);
    TestTrue(TEXT("补齐回填数据后再次开挖只能取回原材料"), Again.Amounts[IronOre] == 0 &&
        Again.Amounts[CopperOre] == 0 && Again.Amounts[Soil] == 3 && Again.Amounts[Stone] == -Fill.Amounts[Stone]);
    Client.CommitBrush(Again, Changed);
    TestTrue(TEXT("回填采样挖走后清除材料覆盖"), Client.FillAt(Ore) == ResourceCount);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHSupportTest, "GalaxyHaven.Chart.Support",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FGHSupportTest::RunTest(const FString&)
{
    using namespace GH::Planet;
    // 两根支柱支撑同一根横梁。去掉外柱后，只有带配重的悬臂应折断。
    const auto Initial = MakeTestHome(2026);
    if (!Initial) return false;
    auto Light = *Initial;
    for (int32 X = 75; X <= 120; ++X)
    {
        Light.Changes.Add(FIntVector(X,0,0), -.5f);
        Light.Changes.Add(FIntVector(X,3,0), -.5f);
    }
    for (int32 Y = 0; Y <= 5; ++Y)
        Light.Changes.Add(FIntVector(120,Y,0), -.5f);
    auto Heavy = Light;
    for (int32 X = 120; X <= 122; ++X)
    for (int32 Z = -2; Z <= 2; ++Z)
        Heavy.Changes.Add(FIntVector(X,5,Z), -.5f);
    const FVector Cut(117,3,0);
    const FIntVector Tip(120,5,0);
    Light.Apply(ETool::Dig, Cut, FVector::ZeroVector);
    TestTrue(TEXT("轻载横梁仍有支撑"), Light.Rocks().IsEmpty() && Light.Density(Tip) < 0);
    Heavy.Apply(ETool::Dig, Cut, FVector::ZeroVector);
    TestTrue(TEXT("弯矩过大导致悬臂断裂"), !Heavy.Rocks().IsEmpty() && Heavy.Density(Tip) > 0);
    TestTrue(TEXT("断口下方保留基座"), Heavy.Density(FIntVector(110,0,0)) < 0);

    // 挖断最后支撑，悬臂跨过 120 米区块边界。每个样点只能转为刚体一次。
    const FVector Last(116,0,0);
    TSet<FIntVector> Changed;
    const auto Dirty = Light.Apply(ETool::Dig, Last, FVector::ZeroVector, &Changed);
    TSet<FIntVector> Detached;
    for (const auto& Rock : Light.Rocks())
    for (const auto& P : Rock->Cells)
    {
        TestTrue(TEXT("脱落样点不重复且从地形移除"), !Detached.Contains(P) && Light.Density(P) > 0);
        Detached.Add(P);
    }
    TestTrue(TEXT("增量包含脱落岩层的全部采样点"), Detached.Difference(Changed).IsEmpty());
    TestTrue(TEXT("跨区块脱落并更新碰撞"), Detached.Contains(Tip) && Dirty.Contains(FIntVector(5,0,0)));
    const int32 Count = Light.Rocks().Num();
    Light.Apply(ETool::Dig, Last, FVector::ZeroVector);
    TestEqual(TEXT("重复挖空处不再产生岩块"), Light.Rocks().Num(), Count);

    auto Bored = *Initial;
    for (int32 Axis = 0; Axis < 3; ++Axis)
    for (int32 I = -55; I <= 55; ++I)
    {
        FIntVector P(0);
        P[Axis] = I;
        Bored.Changes.Add(P, 1.f);
    }
    Bored.Apply(ETool::Dig, FVector(0,0,0), FVector::ZeroVector);
    TestTrue(TEXT("三轴挖通后保留行星主体"), Bored.Rocks().IsEmpty() && Bored.Density(FIntVector(5,5,5)) < 0);

    // 跨越局部受力窗口和多个区块的岩梁。最后切断时应完整分离，不能止步于窗口边缘。
    auto LongBeam = *Initial;
    for (int32 X = 75; X <= 120; ++X)
        LongBeam.Changes.Add(FIntVector(X,0,0), -.5f);
    for (int32 Y = 1; Y <= 60; ++Y)
    for (int32 Z = -2; Z <= 2; ++Z)
        LongBeam.Changes.Add(FIntVector(120,Y,Z), -.5f);
    const double Start = FPlatformTime::Seconds();
    const auto Blocks = LongBeam.Apply(ETool::Dig, Last, FVector::ZeroVector);
    const double Milliseconds = (FPlatformTime::Seconds() - Start) * 1000;
    TestTrue(TEXT("整段岩梁脱落"), LongBeam.Density(FIntVector(120,60,0)) > 0 &&
        Blocks.Contains(FIntVector(5,2,0)) && LongBeam.Rocks().Num() > 1);
    UE_LOG(LogTemp, Display, TEXT("Collapse: 60m beam support=%.2fms pieces=%d"), Milliseconds, LongBeam.Rocks().Num());
    return true;
}
#endif
