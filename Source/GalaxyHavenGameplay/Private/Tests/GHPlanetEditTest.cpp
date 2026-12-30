#if WITH_DEV_AUTOMATION_TESTS

#include "Planet/GHHomeGeometry.h"
#include "Planet/GHTerrainSync.h"
#include "Misc/AutomationTest.h"
#include <limits>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHPlanetEditTest, "GalaxyHaven.Chart.Generation.EditSync",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FGHPlanetEditTest::RunTest(const FString&)
{
    using namespace GH::Planet;
    using namespace GH::Inventory;
    const auto G = DescribePlanet(TEXT("H1"), 200, 2026, 0, TEXT("Home"));
    if (!G) return false;
    const auto Field = FHomeTerrain::Create(*G);
    if (!TestTrue(TEXT("有可应用快照的天然地形"), Field.IsValid())) return false;
    const FIntVector Corner(-24, 0, 0);
    const double Natural = Field->Density(Corner);
    const double Radius = Field->OuterRadius();

    // 将 1024 个回填采样置于同一深层块内，末页只在八块共享点挖一个小洞。
    FGHTerrainPage Head;
    Head.Base = 3;
    Head.Revision = 5;
    Head.Building = 7;
    Head.Total = 1025;
    for (int32 I = 0; I < 1024; ++I)
    {
        auto& Sample = Head.Samples.AddDefaulted_GetRef();
        Sample.Point = FIntVector(-22 + I % 16, 4 + I / 16 % 8, 4 + I / 128);
        Sample.Density = -.5f;
        Sample.FillMaterial = Soil;
    }
    FGHTerrainPage Tail;
    Tail.Base = Head.Base;
    Tail.Revision = Head.Revision;
    Tail.Building = Head.Building;
    Tail.Total = Head.Total;
    Tail.Offset = Head.Samples.Num();
    Tail.Samples.AddDefaulted_GetRef().Point = Corner;
    Tail.Samples[0].Density = .5f;

    FTerrainInbox Inbox;
    if (!TestTrue(TEXT("首包只暂存，收齐同版末包后可以应用"),
        Inbox.Append(Head, 3) && Inbox.Values.Num() < Inbox.Total && Field->GetChanges().IsEmpty() &&
        Inbox.Append(Tail, 3) && Inbox.Values.Num() == Inbox.Total && Inbox.Fills.Num() == 1024)) return false;
    const auto Dirty = Field->ApplyDelta(Inbox.Values, Inbox.Fills);
    const FIntVector Filled = Head.Samples[0].Point;
    if (!TestTrue(TEXT("共享点更新八块，土料和挖空点同时生效"), Dirty.Num() == 8 &&
        Field->Density(Corner) > 0. && Field->FillAt(Filled) == Soil)) return false;
    for (const auto& Chunk : BuildChunks(*Field, Dirty))
        TestTrue(TEXT("八块各自生成空洞边界"), Chunk.Mesh.TriangleCount() > 0);

    // 同一批泥土和石材按库存顺序回填，挖回时不享受天然采集倍率。
    const FVector Sky(0., 0., 160.);
    const auto Paid = Field->PlanBrush(ETool::Fill, Sky, FVector::UpVector, 1);
    if (!TestTrue(TEXT("先扣一份泥土，其余消耗石材"), Paid.Filled.Num() > 1 && Paid.Amounts[Soil] == -1 &&
        Paid.Amounts[Stone] == 1 - Paid.Filled.Num())) return false;
    auto Temporary = Field->GeometrySnapshot(ESurfaceSource::Natural);
    TSet<FIntVector> Changed;
    Temporary.CommitBrush(Paid, Changed);
    FTerrainBrush Dig(ETool::Dig, 6);
    Dig.Harvest = 10;
    TestTrue(TEXT("公共星保留原采集倍率"), Temporary.PlanBrush(Dig, Sky, FVector::UpVector, 0).Amounts[Soil] == 10);
    Dig.bPaidFill = true;
    const auto Recovered = Temporary.PlanBrush(Dig, Sky, FVector::UpVector, 0);
    TestTrue(TEXT("重复挖取不会放大回填收益"), Recovered.Amounts[Soil] == 1 &&
        Recovered.Amounts[Stone] == -Paid.Amounts[Stone]);

    // 与接收端一致，遇到坏包丢弃整批暂存，只有收齐且合法的包才发布。
    Head.Base = Tail.Base = 5;
    Head.Revision = Tail.Revision = 6;
    Tail.Samples[0].Density = 1.f;
    const auto Reject = [&](const TCHAR* Reason, const FGHTerrainPage& Page, bool bWithHead = false)
    {
        FTerrainInbox Batch;
        if (bWithHead && !TestTrue(TEXT("合法首包"), Batch.Append(Head, 5))) return;
        const bool bAccepted = Batch.Append(Page, 5);
        if (bAccepted && Batch.Values.Num() == Batch.Total) Field->ApplyDelta(Batch.Values, Batch.Fills);
        TestFalse(Reason, bAccepted);
    };
    Reject(TEXT("缺少首包"), Tail);
    Reject(TEXT("增量首包不可重入"), Head, true);
    auto Bad = Tail;
    ++Bad.Revision;
    Reject(TEXT("跨修订拼接"), Bad, true);
    Bad = Tail;
    ++Bad.Building;
    Reject(TEXT("同一地形批次不能跨建筑版本拼接"), Bad, true);
    Bad = Head;
    Bad.Building = INDEX_NONE;
    Reject(TEXT("无效的配对建筑版本"), Bad);
    Bad = Tail;
    Bad.Samples[0].Point = Filled;
    Reject(TEXT("跨页重复点"), Bad, true);
    Bad = Head;
    Bad.Base = 2;
    Reject(TEXT("增量基线过期"), Bad);
    Bad = Head;
    Bad.Samples.Pop();
    Reject(TEXT("非末页不满 1024 点"), Bad);
    Bad = Head;
    Bad.RemovedTrees.Add(1);
    Reject(TEXT("非末页夹带砍树记录"), Bad);
    Bad = Head;
    Bad.Samples.Last().Density = std::numeric_limits<float>::quiet_NaN();
    Reject(TEXT("末项密度非法"), Bad);
    Bad = Head;
    Bad.Samples.Last().FillMaterial = CopperOre;
    Reject(TEXT("回填冒充矿石"), Bad);
    Bad = Head;
    Bad.Samples.Last().Density = .5f;
    Reject(TEXT("空气携带材料"), Bad);
    Bad = Head;
    Bad.Samples.Last().Point.X = 1000033;
    Reject(TEXT("格点越界"), Bad);
    TestTrue(TEXT("坏包未替换已发布现场"), Field->GetChanges().Num() == Head.Total &&
        Field->Density(Corner) == .5 && Field->FillAt(Filled) == Soil);

    // 更新中的增量被新快照首包取代。替换后要重建新旧区域的并集。
    FGHTerrainPage Snapshot;
    Snapshot.Revision = 7;
    Snapshot.Total = 1;
    auto& Sample = Snapshot.Samples.AddDefaulted_GetRef();
    Sample.Point = FIntVector(150, 6, 6);
    Sample.Density = -.5f;
    Sample.FillMaterial = Stone;
    Inbox = {};
    if (!TestTrue(TEXT("快照首包替换未完增量"), Inbox.Append(Head, 5) && Inbox.Append(Snapshot, 5) &&
        Inbox.Base == INDEX_NONE && Inbox.Values.Num() == 1 && Inbox.Fills.Num() == 1)) return false;
    const auto Rebuild = Field->ReplaceSnapshot(Inbox.Values, Inbox.Fills);
    TestTrue(TEXT("仅新快照保有回填材料和半径扩展"), Field->FillAt(Filled) == ResourceCount &&
        Field->Density(Corner) == Natural && Field->FillAt(Sample.Point) == Stone && Field->OuterRadius() > Radius);
    TestTrue(TEXT("新旧区块均需刷新"), Rebuild.Num() == Dirty.Num() + 1 && Rebuild.Contains(FIntVector(6,0,0)));
    for (const auto& Key : Dirty) TestTrue(TEXT("快照包含旧块刷新请求"), Rebuild.Contains(Key));
    for (const auto& Chunk : BuildChunks(*Field, Rebuild))
        if (Dirty.Contains(Chunk.Key)) TestEqual(TEXT("深层块复原，无残留洞壁碰撞网格"), Chunk.Mesh.TriangleCount(), 0);

    Inbox = {};
    FGHTerrainPage Empty;
    Empty.Revision = 7;
    if (!TestTrue(TEXT("同版空快照可恢复天然世界"), Inbox.Append(Empty, 7))) return false;
    const auto Clear = Field->ReplaceSnapshot(Inbox.Values, Inbox.Fills);
    TestTrue(TEXT("清除最后一块编辑和回填覆盖"), Clear.Num() == 1 && Clear.Contains(FIntVector(6,0,0)) &&
        Field->GetChanges().IsEmpty() && Field->FillAt(Sample.Point) == ResourceCount && Field->OuterRadius() == Radius);
    return !HasAnyErrors();
}

#endif
