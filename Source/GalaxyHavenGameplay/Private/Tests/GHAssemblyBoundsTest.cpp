#include "Building/GHAssemblyPartition.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Building/GHAssemblyRepeat.h"
#include "Building/GHBlueprintInternal.h"
#include "Building/GHBlueprintTransfer.h"
#include "Building/GHWallCatalog.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHAssemblyBoundsTest, "GalaxyHaven.GameTools.AssemblyBounds",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext |
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHAssemblyBoundsTest::RunTest(const FString&)
{
    using namespace GH::Building;
    using namespace GH::Building::Blueprint;
    FBlueprintDesign Design, ReadBack;
    TArray<uint8> Data;
    for (int32 N : {191,255,256,512})
    {
        for (int32 I = Design.Parts.Num(); I < N; ++I)
        {
            auto& P = Design.Parts.AddDefaulted_GetRef();
            P.Id = I+1;
            P.HostId = I;
            P.Kind = EPart::Module;
            P.Spec.Shape = EGHShape::Tile1;
            P.Spec.Material = 1;
            P.Spec.Finish = I%2;
            P.LocalCm = FIntVector(I*100,0,10);
        }
        if (!TestTrue(TEXT("无根拼装超过字节编号仍保留成员、内部引用与形状"),
            EncodeBlueprint(Design,Data) && DecodeBlueprint(Data,ReadBack) && ReadBack.Parts.Num() == N &&
            ReadBack.Parts.Last().HostId == N-1 && ReadBack.Parts.Last().Spec == Design.Parts.Last().Spec &&
            ReadBack.Parts.Last().LocalCm == FIntVector((N-1)*100,0,10))) return false;
    }
    const auto Saved = Data;
    Design.Parts.AddDefaulted();
    TestTrue(TEXT("第 513 件拒绝且保留旧设计"), !EncodeBlueprint(Design,Data) && Data == Saved);
    Design.Parts.Pop();
    Design.Parts[1].HostId = 2;
    TestFalse(TEXT("自依附拒绝"),EncodeBlueprint(Design,Data));
    Design.Parts[1].HostId = 3;
    TestFalse(TEXT("前向依附环拒绝"),EncodeBlueprint(Design,Data));
    Design.Parts[1].HostId = 1;
    auto Corrupt = Data;
    Corrupt[2] ^= 1;
    TestFalse(TEXT("目录不匹配拒绝"), DecodeBlueprint(Corrupt,ReadBack));
    Corrupt = Data;
    Corrupt.Pop();
    TestTrue(TEXT("末件截断保留原输出"),!DecodeBlueprint(Corrupt,ReadBack) && ReadBack.Parts.Num() == 512);

    FPiece Root;
    Root.Id = Root.FloorId = 72;
    FConstructionPlan Plan;
    TArray<FPiece> World{Root};
    if (!TestTrue(TEXT("无根件挂入已有地基"), Expand(World,Design,Root,0,false,nullptr,Plan) == EPlacement::Ready &&
        Plan.Added.Num() == 512 && Plan.Added[0].HostId == 72)) return false;
    // 单独测量展开与首区挑选，排除射线、承重求解、网络与渲染。
    {
        TArray<double> Samples;
        for (int32 I = -32; I < 501; ++I)
        {
            FConstructionPlan Trial;
            const double Start = FPlatformTime::Seconds();
            const auto Expanded = Expand(World,Design,Root,0,false,nullptr,Trial);
            const auto Partitioned = SelectPartition(Trial,128,64,[](const FPiece&){ return true; });
            const double Us = (FPlatformTime::Seconds()-Start)*1.e6;
            if (Expanded != EPlacement::Ready || Partitioned != EPlacement::Ready || Trial.Added.Num() != 128)
            {
                AddError(TEXT("分区计时夹具未正确展开"));
                return false;
            }
            if (I >= 0) Samples.Add(Us);
        }
        Samples.Sort();
        UE_LOG(LogTemp,Display,TEXT("AssemblyPartition members=512 selected=128 warmup=32 samples=501 p50_us=%.3f p95_us=%.3f"),
            Samples[250],Samples[475]);
    }
    auto Blocked = Plan;
    TestTrue(TEXT("首件不可达时整条依附链均不得施工"),
        SelectPartition(Blocked,128,64,[](const FPiece& P){ return P.Id != 73; }) == EPlacement::TooFar &&
        Blocked.Added.IsEmpty());
    FBuildSite Site;
    Site.Id = FGuid::NewGuid();
    for (int32 Step = 0; Step < 4; ++Step)
    {
        if (!TestTrue(TEXT("每次独立确认 128 件，不生成下一笔请求"),
            SelectPartition(Plan,128,64,[](const FPiece&){ return true; }) == EPlacement::Ready &&
            Plan.Added.Num() == 128 && Plan.Deferred == 384 - Step*128 &&
            Plan.Added[0].Id == 73 + Step*128 && Plan.Added[0].HostId == 72 + Step*128)) return false;
        Site.Built = Plan.Built;
        Site.Revision = Step+1;
        if (!TestTrue(TEXT("待建编号存入私人原址，完整回读后才可发布"),
            PrepareSite(Site,Data) && Data.Num() > 32768 && Data.Num() <= MaxSiteBytes &&
            Site.Built.Last().Id == (Step == 3 ? 584 : -512))) return false;

        World.Append(Plan.Added);
        const auto Next = Expand(World,{},Root,0,false,&Site,Plan);
        if (!TestTrue(TEXT("继续原址时已确认成员不重复收费"), Next == (Step == 3 ? EPlacement::NoChange : EPlacement::Ready)
            && Plan.Added.Num() == 384-Step*128)) return false;
    }
    TArray<uint8> Buffer;
    const uint32 Digest = FCrc::MemCrc32(Data.GetData(),Data.Num());
    const auto Push = [&](int32 Offset, uint32 CRC)
    {
        const auto Bytes = MakeConstArrayView(Data).Slice(Offset,FMath::Min(Data.Num()-Offset, PageBytes));
        return AppendPage(Buffer,MaxSiteBytes,Data.Num(),CRC,Offset,Bytes);
    };
    TestTrue(TEXT("缺页、重复页与乱序页不能提前发布"),
        Push(PageBytes,Digest) == ETransfer::Invalid && Buffer.IsEmpty() &&
        Push(0,Digest) == ETransfer::More && Push(0,Digest) == ETransfer::More &&
        Buffer.Num() == PageBytes && Push(PageBytes*2,Digest) == ETransfer::Invalid && Buffer.IsEmpty());
    for (uint32 CRC : {Digest^1u,Digest})
    {
        ETransfer Result = ETransfer::Invalid;
        for (int32 Offset = 0; Offset < Data.Num(); Offset += PageBytes) Result = Push(Offset,CRC);
        if (CRC != Digest)
            TestTrue(TEXT("摘要错误清理缓冲"),Result == ETransfer::Invalid && Buffer.IsEmpty());
        else
            TestTrue(TEXT("重新上传并完整验证"),Result == ETransfer::Complete && Buffer == Data);
    }
    ++Site.Revision;
    TestFalse(TEXT("原址修订不一致不得覆盖"),DecodeSite(Site,Buffer));
    Site.Built.AddDefaulted();
    TestTrue(TEXT("站点容量预检失败不修改上一笔字节"), !PrepareSite(Site,Buffer) && Buffer == Data);
    FPiece Plate, Post;
    Plate.Id = 2;
    Plate.FloorId = 1;
    Plate.Kind = EPart::Deck;
    Post.Id = 3;
    Post.FloorId = 1;
    Post.HostId = 2;
    Post.Kind = EPart::Post;
    Post.Level = 1;
    FBuildSite Station;
    Station.Id = FGuid::NewGuid();
    Station.Built = {Plate,Post};
    FConstructionPlan Replacement;
    Replacement.ReplacedDeck = 2;
    Replacement.Remounted.Add(3,5);
    Replacement.Added = Station.Built;
    Replacement.Added[0].Kind = EPart::StairDeck;
    Replacement.Added[0].Id = 4;
    Replacement.Added[1].Id = 5;
    Replacement.Added[1].HostId = 4;
    TArray<FSiteUpdate> Updates;
    TestTrue(TEXT("合法换板与子件重挂同时预备新修订，付款前旧映射不变"),
        PrepareUpdates({Station},{Plate,Post},Replacement,Updates) == EPlacement::Ready &&
        Updates.Num() == 1 && Updates[0].Site.Built[0].Kind == EPart::StairDeck &&
        Updates[0].Site.Built[0].Id == 4 && Updates[0].Site.Built[1].HostId == 4 &&
        Updates[0].Site.Built[1].Id == 5 && Station.Built[0].Id == 2 && Station.Revision == 1);
    Station.Revision = MAX_int32;
    TestTrue(TEXT("原址修订耗尽时拒绝施工，已预备映射不变"),
        PrepareUpdates({Station},{Plate,Post},Replacement,Updates) == EPlacement::Limit &&
        Updates.Num() == 1 && Updates[0].Site.Revision == 2);
    // 从悬高的承载板上点选顶梁或任意一根杆，均应保存同一份不含承载板的设计。
    FPiece Base;
    Base.Floor = FTransform(FRotator(0,15,0),FVector(1000,-520,360));
    Base.FloorId = 1;
    Base.HostId = 1;
    Base.Id = 2;
    Base.Kind = EPart::Module;
    Base.Spec.Shape = EGHShape::Tile2;
    Base.Spec.Material = 1;
    Base.LocalCm = FIntVector(80,-50,210);
    auto Left = Base;
    Left.Id = 3;
    Left.HostId = 2;
    Left.Spec.Shape = EGHShape::Rod1;
    Left.LocalCm = FIntVector(70,-40,270);
    auto Right = Left;
    Right.Id = 4;
    Right.LocalCm.X += 20;
    auto Beam = Left;
    Beam.Id = 5;
    Beam.HostId = 3;
    Beam.LinkId = 4;
    Beam.Spec.Shape = EGHShape::Bar1;
    Beam.LocalCm = FIntVector(80,-40,330);
    TArray<FPiece> Originals;
    TArray<uint8> First, Second;
    if (!TestTrue(TEXT("抬高、乱序、双接点的组合保留相同局部厘米和顺序"),
        CaptureBlueprint({Base,Left,Right,Beam},{5,4,3},5,Design,Originals) == EPlacement::Ready &&
        EncodeBlueprint(Design,First) &&
        CaptureBlueprint({Base,Left,Right,Beam},{3,4,5},3,Design,Originals) == EPlacement::Ready &&
        EncodeBlueprint(Design,Second) && First == Second && DecodeBlueprint(Second,ReadBack) &&
        ReadBack.Parts.Num() == 3 && ReadBack.Parts[0].LocalCm == FIntVector(-10,10,50) &&
        ReadBack.Parts[2].HostId == 1 && ReadBack.Parts[2].LinkId == 2)) return false;
    TestTrue(TEXT("缺失承载板不能按地面采集或覆盖原快照"),
        CaptureBlueprint({Left,Right,Beam},{5,4,3},5,Design,Originals) == EPlacement::NeedSupport &&
        Originals.Num() == 3 && Originals[0].LocalCm == Left.LocalCm);
    auto Unlinked = ReadBack;
    Unlinked.Parts[1].LocalCm.X += 80;
    TestTrue(TEXT("不能只靠其中一端入库并伪造另一端"),
        ValidateBlueprint(Unlinked) == EPlacement::NeedSupport && !EncodeBlueprint(Unlinked,Second) && Second == First);
    Base.LocalCm = FIntVector(-80,50,10);
    const FIntVector Points[] = {{-10,10,50},{-10,-10,50},{10,-10,50},{10,10,50}};
    for (int32 Turn = 0; Turn < 4; ++Turn)
    for (bool bMirror : {false,true})
    {
        const auto Target = Points[(Turn+int32(bMirror))%4] + FIntVector(-80,50,20);
        TestTrue(TEXT("四向旋转与镜像在新坐标对齐两个实体接点"),
            Expand({Base},ReadBack,Base,Turn,bMirror,nullptr,Plan) == EPlacement::Ready &&
            Plan.Added.Num() == 3 && Plan.Added[0].LocalCm == Target && Plan.Added[2].Rotation == 6*Turn &&
            Base.Supports(Plan.Added[0]) && Base.Supports(Plan.Added[1]) &&
            Plan.Added[0].Supports(Plan.Added[2]) && Plan.Added[1].Supports(Plan.Added[2]));
    }
    {
        // 模板宽 100 cm、深 20 cm。地基倾斜、镜像并转 90 度后，横向拖动应沿原稿 Y 轴重复。
        Root.Floor = FTransform(FRotator(15,67,-12),FVector(1200,480,-80));
        const auto Eye = Root.Floor.TransformPosition(FVector(20,-25,240));
        const auto Ray = [&](int32 X, int32 Y)
        {
            return (Root.Floor.TransformPosition(FVector(20+X,-25+Y,0))-Eye).GetSafeNormal();
        };
        FIntPoint End(1,1);
        FBlueprintDesign Line;
        const auto Repeat = [&](const FBlueprintDesign& Template, int32 X, int32 Y, int32 Turns = 0, bool bMirror = false)
        {
            return RepeatAssembly(Template,Root,Turns,bMirror,Eye,Ray(0,0),Ray(X,Y),End,Line);
        };
        TestTrue(TEXT("未过半格保留原稿"),
            Repeat(ReadBack,45,-9) == EPlacement::Ready && End == FIntPoint::ZeroValue &&
            EncodeBlueprint(Line,Second) && Second == First);
        if (!TestTrue(TEXT("多组双接点只引用本组，外接点保留"),
            Repeat(ReadBack,-57,4,1,true) == EPlacement::Ready && End == FIntPoint(0,-3) &&
            Line.Parts.Num() == 12 && ValidateLayout(Line) == EPlacement::Ready &&
            Line.Parts[9].HostId == 0 && Line.Parts[9].LocalCm == FIntVector(-10,-50,50) &&
            Line.Parts[11].Id == 12 && Line.Parts[11].HostId == 10 && Line.Parts[11].LinkId == 11)) return false;
        UWorld* Scene = UWorld::CreateWorld(EWorldType::Game,false);
        if (!TestNotNull(TEXT("组合拖放测试世界"),Scene)) return false;
        ON_SCOPE_EXIT { Scene->DestroyWorld(false); };
        const FGHWallCatalog Walls{};
        if (!TestTrue(TEXT("正式装配按四组计价，镜像转向后的每根支座都接触地基"),
            PlanBlueprint(*Scene,Walls,{Root},Line,Root,1,true,nullptr,Plan) == EPlacement::Ready &&
            Plan.Added.Num() == 12 && Plan.Added[9].HostId == Root.Id &&
            Plan.Added[11].LocalCm == FIntVector(-50,0,110) &&
            Plan.Added[11].HostId == Plan.Added[9].Id && Plan.Added[11].LinkId == Plan.Added[10].Id &&
            Plan.Cost.Required(GH::Inventory::Wood) == 12)) return false;
        TestTrue(TEXT("拖出承载板不能保留半笔或向先前一组借支点"),
            Repeat(ReadBack,-302,0) == EPlacement::Ready && End == FIntPoint(-3,0) &&
            PlanBlueprint(*Scene,Walls,{Root},Line,Root,0,false,nullptr,Plan) != EPlacement::Ready &&
            Plan.Added.IsEmpty() && !Plan.Cost.HasCharge());

        FBlueprintDesign Strip;
        auto Tile = ReadBack.Parts[0];
        Tile.Spec.Shape = EGHShape::Triangle;
        Tile.LocalCm = FIntVector(0,0,10);
        Strip.Parts.Add(Tile);
        TestTrue(TEXT("非对称轮廓取实际外沿，镜像时同步换向"),
            Repeat(Strip,197,0) == EPlacement::Ready && Line.Parts.Num() == 2 && Line.Parts[1].LocalCm.X == 195 &&
            Repeat(Strip,197,0,0,true) == EPlacement::Ready && Line.Parts.Num() == 2 && Line.Parts[1].LocalCm.X == 200);
        Strip.Parts.Reset();
        Tile.Spec.Shape = EGHShape::Tile1;
        for (int32 I = 0; I < 16; ++I)
        {
            Tile.Id = I+1;
            Tile.LocalCm.Y = I*100;
            Strip.Parts.Add(Tile);
        }
        TestTrue(TEXT("恰好八份共 128 件"),Repeat(Strip,700,0) == EPlacement::Ready &&
            End == FIntPoint(7,0) && Line.Parts.Num() == 128 && Line.Parts.Last().LocalCm.X == 700);
        TestTrue(TEXT("数量越界、射线平行、有根设计都不替换旧预览"),
            Repeat(Strip,800,0) == EPlacement::Limit &&
            RepeatAssembly(Strip,Root,0,false,Eye,Ray(0,0),Root.Floor.GetUnitAxis(EAxis::X),End,Line) == EPlacement::Miss &&
            Repeat(BlueprintPreset(0),100,0) == EPlacement::Invalid && End == FIntPoint(7,0) && Line.Parts.Num() == 128);
        Tile.Id = 17;
        Tile.LocalCm.Y += 100;
        Strip.Parts.Add(Tile);
        TestTrue(TEXT("八份共 136 件超单笔上限"),Repeat(Strip,700,0) == EPlacement::Limit);
        Strip.Parts.SetNum(1);
        Strip.Parts[0].LocalCm.X = MAX_int32-1024;
        TestTrue(TEXT("坐标越界拒绝且保留上次成功的结果"),
            Repeat(Strip,100,0) == EPlacement::Limit && End == FIntPoint(7,0) && Line.Parts.Num() == 128);
    }
    UE_LOG(LogTemp,Display,TEXT("AssemblyBounds members=512 bytes=%d siteBytes=%d pages=%d"),
        Saved.Num(),Data.Num(),FMath::DivideAndRoundUp(Data.Num(),PageBytes));
    return true;
}
#endif
