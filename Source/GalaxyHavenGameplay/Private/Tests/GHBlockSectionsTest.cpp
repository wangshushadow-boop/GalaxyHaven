#include "Building/GHBlockGrid.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Building/GHBlockGeometry.h"
#include "Building/GHBlockGridInternal.h"
#include "Building/GHBlockReplica.h"
#include "Building/GHBuildingSync.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHBlockSectionsTest, "GalaxyHaven.GameTools.BlockSections",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext |
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHBlockSectionsTest::RunTest(const FString&)
{
    using namespace GH::Building;
    namespace B = GH::Building::Block;
    TArray<TArray<uint8>> Components;
    TArray<B::FChange> Changes;
    const FIntVector First(0,0,0), Last(0,95,0);
    if (!TestTrue(TEXT("六段连成一根贯穿九十六格的柱，碰撞按层合并"),
        B::PlanEdit({}, {B::ETool::Line,B::Copper,Last,First},Changes,Components) &&
        Components.Num() == 1 && B::Boxes(Components[0]).Num() == 6 && Changes.Num() == 96 &&
        B::Find(Components[0],B::Index(Last)) == B::Copper)) return false;
    const auto Column = Components[0];
    TestTrue(TEXT("单笔申请 513 格拒绝且保持结果"),
        !B::PlanEdit(Column,{B::ETool::Line,B::Wood,First,{0,512,0}},Changes,Components) &&
        Components.Num() == 1 && Components[0] == Column && Changes.Num() == 96);

    for (int32 Y : {-17,-16,-1,0,15,16,95,96,4096,65536,10000000})
    {
        const FIntVector Point(-10,Y,-10);
        const int64 Key = B::Index(Point);
        TestTrue(TEXT("段号向下取整与有符号地址往返"), B::ValidIndex(Key) && B::Coord(Key) == Point &&
            B::LocalIndex(Key) == ((Y % 16 + 16) % 16) * 400 && B::SectionOf(Key) == FMath::FloorToInt(double(Y)/16.));
    }
    TestTrue(TEXT("拒绝数值溢出与非法段内地址"), !B::ValidIndex(MIN_int64) && !B::ValidIndex(MAX_int64) &&
        !B::ValidIndex(6400) && !B::ValidIndex(-1) &&
        !B::Contains({0,MAX_int32,0}) && !B::Contains({0,MIN_int32,0}));
    TestTrue(TEXT("有符号跨段 512 格不受原六层限制"),
        B::PlanEdit({}, {B::ETool::Line,B::Copper,{0,494,0},{0,-17,0}},Changes,Components) &&
        Changes.Num() == 512 && Components.Num() == 1 && B::Valid(Components[0]) &&
        B::Boxes(Components[0]).Num() == 33);
    TArray<uint8> Sparse;
    for (int32 Y : {-1,0,15,65536}) B::Append(Sparse,B::Index({0,Y,0}),B::Wood);
    TestTrue(TEXT("相隔 4096 段不能把压紧后的临时地址当成邻居"),
        B::PlanEdit(Sparse,{B::ETool::Erase,0,{0,0,0},{0,0,0}},Changes,Components) &&
        Components.Num() == 3 && B::Find(Components.Last(),B::Index({0,65536,0})) == B::Wood);
    // 同样两段，拉开 4096 段距离不增加临时材料区。全程只测改形和连通分片。
    for (int32 Gap : {2,4096})
    {
        TArray<uint8> Input;
        B::Append(Input,B::Index({0,15,0}),B::Stone);
        B::Append(Input,B::Index({0,Gap*16,0}),B::Stone);
        B::FSectionLayout Layout;
        if (!TestTrue(TEXT("空区间只保留一行隔离格"), Layout.Include(Input) && Layout.Prepare() &&
            Layout.Starts.Num() == 2 && Layout.Num() == 13200)) return false;
        TArray<double> Samples;
        for (int32 Trial = -32; Trial < 501; ++Trial)
        {
            const uint64 Start = FPlatformTime::Cycles64();
            const bool bOk = B::PlanEdit(Input,{B::ETool::Place,B::Stone,{1,15,0},{1,15,0}},Changes,Components);
            const uint64 Elapsed = FPlatformTime::Cycles64() - Start;
            if (!bOk || Changes.Num() != 1 || Components.Num() != 2) return false;
            if (Trial >= 0) Samples.Add(FPlatformTime::ToSeconds64(Elapsed) * 1.e6);
        }
        Samples.Sort();
        UE_LOG(LogTemp, Display, TEXT("SparseSections gap=%d workBytes=%d samples=501 p50_us=%.3f p95_us=%.3f"),
            Gap,Layout.Num()*4,Samples[250],Samples[475]);
    }
    FPiece Deck;
    Deck.Kind = EPart::Deck;
    for (int32 Level = 1; Level < 6; ++Level)
    {
        const FIntVector Below(0,16*Level-1,0), Above(0,16*Level,0);
        Deck.Level = Level - 1;
        TestTrue(TEXT("段边界无误差，只有上段首格落在板上"), B::Center(Below).Z + 10 == 320.*Level &&
            B::Center(Above).Z - 10 == 320.*Level && B::TouchBase(Deck,Above) && !B::TouchBase(Deck,Below));
        Deck.Kind = EPart::StairDeck;
        TestFalse(TEXT("梯口不提供虚假支点"), B::TouchBase(Deck,Above));
        Deck.Kind = EPart::Deck;
        if (!TestTrue(TEXT("跨段击穿后按真实六面连通分为两片"),
            B::PlanEdit(Column,{B::ETool::Erase,0,Above,Above},Changes,Components) &&
            Components.Num() == 2 && Changes.Num() == 1 && Changes[0].Index == B::Index(Above))) return false;
        const auto Mask = B::DirtyChunks(Column, Components[0]);
        TestTrue(TEXT("跨段下邻的外露面同步变脏"), Mask.Contains(B::Chunk(Below)));
    }

    Deck.Level = 0;
    Deck.Kind = EPart::StairDeck;
    const FIntVector Edge(0,16,7);
    TestTrue(TEXT("同一积木位在旋转前有板边"), B::TouchBase(Deck,Edge));
    Deck.Rotation = 12;
    TestFalse(TEXT("楼板旋转半圈后支点落入梯口"), B::TouchBase(Deck,Edge));
    Deck.Kind = EPart::Deck;
    Deck.Rotation = 0;
    Deck.Drill.Remaining = .5f;
    Deck.Drill.Boxes.Add(FBox::BuildAABB(FVector(-100,0,0),FVector(100,200,10)));
    TestTrue(TEXT("只认钻后余料的上表面"), B::TouchBase(Deck,Edge) && !B::TouchBase(Deck,{0,16,-1}));

    TArray<uint8> Upper, Hits;
    for (int32 Y = 78; Y <= 81; ++Y)
    {
        const int64 K = B::Index({0,Y,0});
        B::Append(Upper,K,B::Wood);
        if (Y == 79 || Y == 80) B::Append(Hits,K,B::Wood);
    }
    const int64 Wounded = B::Index({0,80,0}), Broken = B::Index({0,79,0});
    TMap<int64,int32> Scars{{Broken,10}};
    if (!TestTrue(TEXT("高层跨段炮击和稀疏伤痕继续使用全局格号"),
        B::PlanShell(Upper,Hits,12,Scars,Changes,Components) && Changes.Num() == 1 &&
        Changes[0].Index == Broken && Components.Num() == 2 && Scars.Num() == 1 &&
        Scars.FindRef(Wounded) == 10 && B::Find(Components[1],Wounded) == B::Wood)) return false;
    const auto Boxes = B::Boxes(Components[1]);
    TestTrue(TEXT("只展开最上段，合并碰撞仍在六楼"), Boxes.Num() == 1 &&
        Boxes[0].Center.Z == 1620. && Boxes[0].Extent.Z == 20.);

    TArray<uint8> Full;
    for (int32 S = -3; S < 3; ++S)
        for (int32 I = 0; I < B::SectionCells; ++I) B::Append(Full,B::SectionStart(S) + I,1 + I % 4);
    FGHPlacedPart Wire;
    Wire.Id = 5;
    Wire.Kind = uint8(EPart::Block);
    B::Pack({},Full,Wire.BlockWords);
    TestTrue(TEXT("每段 1602 字，六段共 9612 字"), Wire.BlockWords.Num() == 9612);
    TArray<FGHPlacedPart> Outgoing{Wire};
    FInbox Inbox;
    int32 Offset = 0, WordOffset = 0;
    for (int32 Step = 0; Step < 5; ++Step)
    {
        FGHBuildingPage Page;
        FillBuildingPage(Page,Outgoing,PageSize,Offset,WordOffset);
        if (!TestTrue(TEXT("跨段分页，尾页以前不暴露半个构件"),
            Page.Records.Num() == 1 && Page.Records[0].BlockWords.Num() == (Step == 4 ? 1420 : 2048) &&
            Page.WordOffset == 2048 * Step && Inbox.Append(Page) == (Step < 4 ? EPage::More : EPage::Complete) &&
            Inbox.Records.Num() == int32(Step == 4))) return false;
        if (Step < 4)
            TestTrue(TEXT("重放分片不拼接"), Inbox.Append(Page) == EPage::Invalid);
    }
    TArray<uint8> Restored;
    TestTrue(TEXT("分页组装完整且格号、材质一致"), Offset == 1 && WordOffset == 0 &&
        B::Unpack({},Inbox.Records[0].BlockWords,Restored) && Restored == Full);
    AddInfo(FString::Printf(TEXT("SparseSections denseBytes=%d pages=%d"),Wire.BlockWords.Num() * 4,5));
    // 40 个满段和末段 6144 格。单件总字数大于 UE 单数组可传长度，网络中每页独立受限。
    Full.Reset(B::MaxCells * B::Stride);
    for (int32 I = 0; I < B::MaxCells; ++I)
        B::Append(Full,B::SectionStart(I / B::SectionCells) + I % B::SectionCells,1 + I % 4);
    B::Pack({},Full,Wire.BlockWords);
    Outgoing = {Wire};
    Inbox = {};
    Offset = WordOffset = 0;
    const auto* Frozen = Outgoing[0].BlockWords.GetData();
    if (!TestTrue(TEXT("单片超过 65535 字"),Wire.BlockWords.Num() == 65682)) return false;
    FInbox Lost;
    for (int32 Step = 0; Step < 33; ++Step)
    {
        FGHBuildingPage Page;
        FillBuildingPage(Page,Outgoing,PageSize,Offset,WordOffset);
        if (!TestTrue(TEXT("每端待发副本只复制当前页，单件长度不截断，未收齐不对外发布"),
            Page.Records.Num() == 1 && Page.Records[0].BlockWords.Num() == (Step == 32 ? 146 : 2048) &&
            Page.WordTotal == 65682 && Page.WordOffset == 2048*Step &&
            Frozen == Outgoing[0].BlockWords.GetData() && Outgoing[0].BlockWords.Num() == 65682 &&
            Inbox.Append(Page) == (Step == 32 ? EPage::Complete : EPage::More) &&
            Inbox.Records.Num() == int32(Step == 32))) return false;
        if (Step == 0) TestTrue(TEXT("单独连接开始收件"),Lost.Append(Page) == EPage::More);
        if (Step == 1)
        {
            auto Forged = Page;
            Forged.WordTotal = B::MaxWords+1;
            TestTrue(TEXT("拒绝超长重组请求"),Lost.Append(Forged) == EPage::Invalid && Lost.Records.IsEmpty());
            Forged = Page;
            ++Forged.Revision;
            TestTrue(TEXT("拒绝混合版本"),Lost.Append(Forged) == EPage::Invalid && Lost.Records.IsEmpty());
            Forged = Page;
            ++Forged.Records[0].ShapeCRC;
            TestTrue(TEXT("拒绝不同几何的后续分片"),Lost.Append(Forged) == EPage::Invalid && Lost.Records.IsEmpty());
        }
        if (Step == 2)
        {
            TestTrue(TEXT("漏页不能发布半片，其他连接不受影响"), Lost.Append(Page) == EPage::Invalid &&
                Lost.Records.IsEmpty() && Lost.BlockWords.Num() == PageWords);
            Lost = {};
            TestTrue(TEXT("重连不保留上次片段"),Lost.BlockWords.IsEmpty() && Lost.Records.IsEmpty());
        }
    }
    if (!TestTrue(TEXT("最大单件全部接收后精确恢复"), Offset == 1 && WordOffset == 0 &&
        Outgoing[0].BlockWords == Wire.BlockWords && B::Unpack({},Inbox.Records[0].BlockWords,Restored) &&
        Restored == Full)) return false;
    UE_LOG(LogTemp,Display,TEXT("SparseSections solids=262144 words=%d pages=33"),Wire.BlockWords.Num());
    for (int32 N : {2047,2048,2049})
    {
        FGHBuildingPage Page;
        Page.Total = 2;
        Page.Records.SetNum(2);
        Page.Records[0].BlockWords.SetNumZeroed(N - 14);
        Page.Records[1].WallDamage.AddDefaulted();
        Page.Records[1].Drill.Remaining = .5f;
        Page.Records[1].Drill.Boxes.Add(FBox::BuildAABB(FVector::ZeroVector,FVector(10)));
        FInbox Mixed;
        TestTrue(TEXT("积木、墙损伤和钻切混合按字数限制"), Mixed.Append(Page) ==
            (N > PageWords ? EPage::Invalid : EPage::Complete));
    }
    return true;
}
#endif
