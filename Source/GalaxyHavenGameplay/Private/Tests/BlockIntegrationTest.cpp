#include "Building/GHBlockGrid.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Building/GHBlockMaterial.h"
#include "Building/GHBuildingReplica.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHBlockIntegrationTest, "GalaxyHaven.GameTools.BlockIntegration",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext |
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHBlockIntegrationTest::RunTest(const FString&)
{
    using namespace GH::Building;
    namespace B = GH::Building::Block;
    const FIntVector Left(-1,0,2), Right(1,0,2);
    const FTransform Floor(FQuat(FVector::RightVector,1.2),FVector(1800,700,29100));
    TArray<FPiece> Pieces;
    Pieces.SetNum(3);
    for (int32 I = 0; I < Pieces.Num(); ++I)
    {
        auto& P = Pieces[I];
        P.Floor = Floor;
        P.Id = I + 1;
        P.FloorId = 1;
        P.Kind = I == 0 ? EPart::Foundation : EPart::Block;
    }
    auto& Base = Pieces[0];
    auto& Bridge = Pieces[1];
    auto& Other = Pieces[2];
    B::Append(Bridge.Cells,B::Index(Left),B::Wood);
    B::Append(Other.Cells,B::Index(Right),B::Wood);
    const auto Supported = [&]()
    {
        return Failures(Pieces,Floor).IsEmpty() && DetachedGroups(Pieces,1).IsEmpty();
    };
    const auto Wire = [](const FPiece& P, int32 Rev, const FGHPlacedPart* Old = nullptr)
    {
        FGHPlacedPart Record;
        Record.Id = P.Id;
        Record.FloorId = P.FloorId;
        Record.Kind = uint8(P.Kind);
        Record.Floor = P.Floor;
        Record.FoundationDepth = P.FoundationDepth;
        Record.GroupId = P.GroupId;
        Record.Revision = Rev;
        Record.bRemoved = P.bRemoved;
        Record.Cells = P.Cells;
        PackWall(Record,Old);
        return Record;
    };

    // 两个分离的支点可以共享地基，接收顺序与构件编号无关。
    TArray<FGHPlacedPart> Current;
    int32 Version = INDEX_NONE;
    if (!TestTrue(TEXT("同地基两片独立承重，初始快照按编号恢复"),
        Supported() && ApplyRecords(Current,Version,INDEX_NONE,1,
            {Wire(Other,1),Wire(Base,1),Wire(Bridge,1)}) == EApply::Applied &&
        Current.Num() == 3 && Current[1].Cells == Bridge.Cells && Current[2].Cells == Other.Cells)) return false;

    TArray<uint8> Posts = Bridge.Cells;
    Posts.Append(Other.Cells);
    TArray<B::FChange> Changes;
    TArray<TArray<uint8>> Components;
    GH::Inventory::FAmounts Cost{};
    if (!TestTrue(TEXT("跨分块铺三格桥面，合为一片"),
        B::PlanEdit(Posts,{B::ETool::Line,B::Wood,{-1,1,2},{1,1,2}},Changes,Components) &&
        B::PlanCost(B::ETool::Line,Changes,Cost) && Cost[GH::Inventory::Wood] == -3 &&
        Components.Num() == 1 && Components[0].Num() == 5 * B::Stride)) return false;
    Bridge.Cells = Components[0];
    Other.Cells.Reset();
    Other.bRemoved = true;
    const auto Joined = Wire(Bridge,2,&Current[1]);
    const auto Removed = Wire(Other,2,&Current[2]);
    const auto Reject = [&](int32 BaseRev, int32 Rev, TConstArrayView<FGHPlacedPart> Records)
    {
        const int32 OldVersion = Version;
        const auto Saved = Current;
        if (ApplyRecords(Current,Version,BaseRev,Rev,Records) != EApply::NeedSnapshot ||
            Version != OldVersion || Current.Num() != Saved.Num()) return false;
        for (int32 I = 0; I < Saved.Num(); ++I)
            if (!FGHPlacedPart::StaticStruct()->CompareScriptStruct(&Current[I],&Saved[I],0)) return false;
        return true;
    };
    auto Corrupt = Removed;
    Corrupt.ShapeCRC ^= 1;
    TestTrue(TEXT("缺少清除记录会留下重叠，第二条校验失败也要回滚首条"),
        Reject(1,2,{Joined}) && Reject(1,2,{Joined,Corrupt}));
    if (!TestTrue(TEXT("同一笔同步合片与旧片清空"),
        Supported() && Bridge.MassKg() == 20. && ApplyRecords(Current,Version,1,2,{Joined,Removed}) == EApply::Applied &&
        Current[1].Cells == Bridge.Cells && Current[2].bRemoved && Current[2].Cells.IsEmpty())) return false;

    // 同材质重放不会产生写入。换石后重建材质的默认耐久，首击减伤不同。
    const int32 Damaged = B::RemainingHP(B::Find(Bridge.Cells,B::Index(Right)),20,12);
    TestTrue(TEXT("受损木墩同材重放无变化，修满费用为一木"),
        Damaged == 10 && !B::PlanEdit(Bridge.Cells,{B::ETool::Replace,B::Wood,Right,Right},Changes,Components) &&
        Components.Num() == 1 && Components[0] == Bridge.Cells &&
        B::PlanCost(B::ETool::Repair,{{B::Index(Right),B::Wood,B::Wood}},Cost) && Cost[GH::Inventory::Wood] == -1);
    if (!TestTrue(TEXT("右墩换石仅写一格"),
        B::PlanEdit(Bridge.Cells,{B::ETool::Replace,B::Stone,Right,Right},Changes,Components) &&
        Components.Num() == 1 && Changes.Num() == 1 && Changes[0].Before == B::Wood && Changes[0].After == B::Stone &&
        B::PlanCost(B::ETool::Replace,Changes,Cost) && Cost[GH::Inventory::Stone] == -1 &&
        Cost[GH::Inventory::Wood] == 0)) return false;
    Bridge.Cells = Components[0];
    const auto Stone = Wire(Bridge,3,&Current[1]);
    if (!TestTrue(TEXT("换料只传一字，未改变占位但质量和材质必须更新"),
        Supported() && Bridge.MassKg() == 32. && Stone.BlockWords.Num() == 3 && Reject(1,3,{Stone}) &&
        ApplyRecords(Current,Version,2,3,{Stone}) == EApply::Applied && Current[1].Cells == Bridge.Cells &&
        ApplyRecords(Current,Version,2,3,{Stone}) == EApply::Ignored)) return false;

    const auto BreakPost = [&](FIntVector Post, int32 Hits)
    {
        const auto Material = B::Find(Bridge.Cells,B::Index(Post));
        int32 HP = B::MaxHP(Material);
        for (int32 N = 1; N <= Hits; ++N)
        {
            HP = B::RemainingHP(Material,HP,12);
            if (HP < 0 || (HP == 0) != (N == Hits)) return false;
            if (HP && (Current[1].Cells != Bridge.Cells || !Supported())) return false;
        }
        if (!B::PlanEdit(Bridge.Cells,{B::ETool::Erase,0,Post,Post},Changes,Components) ||
            Changes.Num() != 1 || Components.Num() != 1 || !B::PlanCost(B::ETool::Shoot,Changes,Cost) ||
            Cost != GH::Inventory::FAmounts{}) return false;
        Bridge.Cells = Components[0];
        return true;
    };
    if (!TestTrue(TEXT("木墩两发打穿，三格桥面仍连到跨块石墩"),
        BreakPost(Left,2) && Supported() && Bridge.MassKg() == 28. &&
        ApplyRecords(Current,Version,3,4,{Wire(Bridge,4,&Current[1])}) == EApply::Applied &&
        Current[1].Cells == Bridge.Cells)) return false;
    if (!TestTrue(TEXT("五发打穿石墩后只失去桥面，悬空静态增量拒绝"),
        BreakPost(Right,5) && Bridge.MassKg() == 12. && Failures(Pieces,Floor) == TArray<int32>{1} &&
        DetachedGroups(Pieces,1) == TArray<TArray<int32>>{{2}} &&
        Reject(4,5,{Wire(Bridge,5,&Current[1])}))) return false;
    Bridge.GroupId = 2;
    const auto Fallen = Wire(Bridge,5,&Current[1]);
    if (!TestTrue(TEXT("同一份三格材料转入动态组，静态不重复脱落"),
        ApplyRecords(Current,Version,4,5,{Fallen}) == EApply::Applied && Supported() &&
        Current[1].GroupId == 2 && Current[1].Cells == Bridge.Cells)) return false;
    TArray<FGHPlacedPart> Late;
    int32 LateVersion = INDEX_NONE;
    TestTrue(TEXT("晚加入从快照得到与连续增量相同的分组和材料"),
        ApplyRecords(Late,LateVersion,INDEX_NONE,5,{Wire(Other,2),Wire(Bridge,5),Wire(Base,1)}) == EApply::Applied &&
        LateVersion == Version && Late.Num() == Current.Num() && Late[1].GroupId == 2 &&
        Late[1].Cells == Current[1].Cells && Late[2].bRemoved);
    Bridge.GroupId = 0;

    // 地基质量 1920 kg。仅 +X 半侧接地，重心向 -X 偏移最多可容忍 10 cm。
    // 同一列位于 X=-190 cm。木列偏移约 3.9 cm，石列约 14.6 cm。
    const auto Column = [&](uint8 Material)
    {
        Bridge.Cells.Reset();
        for (int32 Y = 0; Y < 10; ++Y) B::Append(Bridge.Cells,B::Index({0,Y,9}),Material);
    };
    Base.Contacts = 0x1f8;
    Column(B::Wood);
    TestTrue(TEXT("同一偏心木列仍在接触面容差内"), Supported());
    Column(B::Stone);
    TestTrue(TEXT("换成石列后地基偏载，柱和地基保持一组"),
        Failures(Pieces,Floor).Contains(0) && DetachedGroups(Pieces,1) == TArray<TArray<int32>>{{1,2}});
    Base.Contacts = 0x03f;
    TestTrue(TEXT("支点移至负半轴后恢复稳定"), Supported());
    return true;
}
#endif
