#include "Building/GHBuildingReplica.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHGridReplicaTest, "GalaxyHaven.GameTools.GridReplica",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext |
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHGridReplicaTest::RunTest(const FString&)
{
    using namespace GH::Building;
    FGHPlacedPart Floor;
    Floor.Id = Floor.FloorId = Floor.Revision = 1;
    Floor.Floor = FTransform::Identity;
    Floor.FoundationDepth = 40;
    auto Panel = Floor;
    Panel.Id = 2;
    Panel.Kind = uint8(EPart::Wall);
    TArray<FGHPlacedPart> Current;
    int32 Version = INDEX_NONE;
    if (!TestTrue(TEXT("从未编辑的整墙开始"),
        ApplyRecords(Current,Version,INDEX_NONE,1,{Floor,Panel}) == EApply::Applied)) return false;

    Panel.WallId = Panel.Id;
    Panel.Revision = 2;
    for (int32 I = 0; I < Wall::Count; ++I) Panel.Cells.Add(Wall::Original(I));
    Panel.Cells[13 * Wall::Columns + 16] = 1;
    auto First = Panel;
    PackWall(First,&Current[1]);
    if (!TestTrue(TEXT("原墙顶端新添一格，只发一块，块内保留原有五行"),
        First.Cells.IsEmpty() && First.Blocks.Num() == 1 && First.Blocks[0].Index == 7 &&
        First.Blocks[0].Solid == 0x1ffffffffffULL &&
        ApplyRecords(Current,Version,1,2,{First}) == EApply::Applied &&
        Current[1].Cells == Panel.Cells && Current[1].Blocks.IsEmpty())) return false;

    const auto Before = Current;
    Panel.Revision = 3;
    for (int32 Row = 14; Row <= 16; ++Row) Panel.Cells[Row * Wall::Columns + 16] = 1;
    Panel.Cells[16 * Wall::Columns + 15] = 1;
    auto Next = Panel;
    PackWall(Next,&Current[1]);
    if (!TestTrue(TEXT("跨行列块边界，块按序且只含最终值"),
        Next.Blocks.Num() == 3 && Next.Blocks[0].Index == 7 &&
        Next.Blocks[1].Index == 11 && Next.Blocks[1].Solid == 128 &&
        Next.Blocks[2].Index == 12 && Next.Blocks[2].Solid == 1)) return false;

    const auto Reject = [&](const FGHPlacedPart& Wire, bool bSnapshot = false)
    {
        const auto Result = bSnapshot ? ApplyRecords(Current,Version,INDEX_NONE,3,{Floor,Wire}) :
            ApplyRecords(Current,Version,2,3,{Wire});
        if (Result != EApply::NeedSnapshot || Version != 2 || Current.Num() != Before.Num()) return false;
        for (int32 I = 0; I < Before.Num(); ++I)
            if (!FGHPlacedPart::StaticStruct()->CompareScriptStruct(&Before[I], &Current[I], 0)) return false;
        return true;
    };
    auto Bad = Next;
    Bad.WallCoverCuts = 1;
    TestTrue(TEXT("未重新计算摘要的封边缺口被拒绝"), Reject(Bad));
    Bad = Panel;
    Bad.WallCoverCuts = uint64(1) << 8;
    PackWall(Bad,&Current[1]);
    TestTrue(TEXT("缺口不可占用上扩实格"), Reject(Bad));
    Bad = Panel;
    Bad.WallCoverCuts = uint64(1) << 40;
    PackWall(Bad,&Current[1]);
    TestTrue(TEXT("缺口不能溢出顶部两行"), Reject(Bad));
    {
        auto Breach = Current[1];
        Breach.Revision = 3;
        Breach.Cells[13 * Wall::Columns + 16] = 0;
        Breach.WallCoverCuts = uint64(1) << 8;
        auto Delta = Breach;
        PackWall(Delta,&Current[1]);
        PackWall(Breach);
        auto Live = Current;
        TArray<FGHPlacedPart> Joined;
        int32 LiveRevision = 2, JoinedRevision = INDEX_NONE;
        TestTrue(TEXT("钻穿上扩格后增量与晚加入快照保留同一段缺口"),
            ApplyRecords(Live,LiveRevision,2,3,{Delta}) == EApply::Applied &&
            ApplyRecords(Joined,JoinedRevision,INDEX_NONE,3,{Floor,Breach}) == EApply::Applied &&
            Live[1].WallCoverCuts == Breach.WallCoverCuts && Joined[1].WallCoverCuts == Breach.WallCoverCuts);
    }
    Bad = Next;
    Bad.Blocks.RemoveAt(1);
    TestTrue(TEXT("漏掉有变化的块需要补快照，不能部分提交"), Reject(Bad));
    Bad = Next;
    Bad.Blocks.Insert(Next.Blocks[0],0);
    TestTrue(TEXT("重复块不能覆盖"), Reject(Bad));
    Bad = Next;
    Bad.Blocks.Swap(0,1);
    TestTrue(TEXT("块顺序非法"), Reject(Bad));
    Bad = Next;
    Bad.Blocks.Last().Solid |= uint64(1) << 63;
    TestTrue(TEXT("末行块禁止写入墙外格"), Reject(Bad));
    Bad = Next;
    Bad.GroupId = Panel.Id;
    TestTrue(TEXT("归属也参与校验"), Reject(Bad));
    Bad = Next;
    Bad.Slot = 1;
    TestTrue(TEXT("原墙槽位参与形状校验"), Reject(Bad));
    Bad = Panel;
    Bad.Slot = 1;
    PackWall(Bad,&Current[1]);
    TestTrue(TEXT("重算校验后单片根墙增量仍不能改槽"), Reject(Bad));
    Bad = Panel;
    Bad.Slot = 1;
    PackWall(Bad);
    TestTrue(TEXT("重算校验后单片根墙快照仍不能改槽"), Reject(Bad,true));
    TestTrue(TEXT("拒绝直接携带本地格表"), Reject(Panel));
    if (!TestTrue(TEXT("失败后仍可接收原增量"),
        ApplyRecords(Current,Version,2,3,{Next}) == EApply::Applied &&
        Current[1].Cells == Panel.Cells)) return false;

    TArray<FGHPlacedPart> Late;
    int32 LateVersion = INDEX_NONE;
    auto Snapshot = Panel;
    PackWall(Snapshot);
    auto Recovered = Before;
    int32 RecoveredVersion = 2;
    TestTrue(TEXT("改槽被拒后的原位置快照仍可恢复"),
        ApplyRecords(Recovered,RecoveredVersion,INDEX_NONE,3,{Snapshot,Floor}) == EApply::Applied &&
        RecoveredVersion == 3 && Recovered[1].Slot == 0 && Recovered[1].Cells == Current[1].Cells);
    TestTrue(TEXT("晚加入者从空白恢复，与连续接收变化块一致"),
        ApplyRecords(Late,LateVersion,INDEX_NONE,3,{Snapshot,Floor}) == EApply::Applied &&
        LateVersion == Version && Late[1].Cells == Current[1].Cells);

    Panel.Revision = 4;
    Panel.Cells[16 * Wall::Columns + 15] = Panel.Cells[16 * Wall::Columns + 16] = 0;
    auto Trim = Panel;
    PackWall(Trim,&Current[1]);
    if (!TestTrue(TEXT("整块变空要发送零，未变块省略"),
        Trim.Blocks.Num() == 2 && Trim.Blocks[0].Solid == 0 && Trim.Blocks[1].Solid == 0 &&
        ApplyRecords(Current,Version,3,4,{Trim}) == EApply::Applied &&
        Current[1].Cells == Panel.Cells)) return false;

    Panel.Revision = 5;
    Panel.GroupId = Panel.Id;
    auto Transfer = Panel;
    PackWall(Transfer,&Current[1]);
    TestTrue(TEXT("转为残件只变归属时不重复发送材料"),
        Transfer.Blocks.IsEmpty() && ApplyRecords(Current,Version,4,5,{Transfer}) == EApply::Applied &&
        Current[1].GroupId == Panel.Id && Current[1].Cells == Panel.Cells);
    return true;
}
#endif
