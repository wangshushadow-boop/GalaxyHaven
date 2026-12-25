#include "Building/GHBlueprintInternal.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Building/GHAssemblyGroups.h"
#include "Building/GHAssemblyEdit.h"
#include "Building/GHAssemblyRepeat.h"
#include "Building/GHAssemblyRefit.h"
#include "Building/GHBlockTypes.h"
#include "Building/GHModulePlacement.h"
#include "Building/GHBlueprintTransfer.h"
#include "Building/GHBuildGeometry.h"
#include "Building/GHWallCatalog.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHAssemblySocketsTest, "GalaxyHaven.GameTools.AssemblySockets",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext |
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHAssemblySocketsTest::RunTest(const FString&)
{
    using namespace GH::Building;
    using namespace GH::Building::Blueprint;
    // 两座相邻地基，临缝两根边柱相距 40 cm。坐标预期独立于正式选位实现。
    const FIntPoint Axis[] = {{1,0},{0,1},{-1,0},{0,-1}};
    const auto MakeSeats = [&](int32 Side, int32 Base)
    {
        TArray<FPiece> Items;
        Items.SetNum(4);
        const FTransform Root(FRotator(13.,Base,-5.),FVector(2010,-820,1240));
        for (int32 I = 0; I < 2; ++I)
        {
            auto& Floor = Items[I];
            Floor.Id = Floor.FloorId = Base+I;
            Floor.Floor = FTransform(Root.GetRotation(),Root.TransformPosition(
                FVector(I*400*Axis[Side].X,I*400*Axis[Side].Y,0)));
            auto& Post = Items[I+2];
            Post.Kind = EPart::Post;
            Post.Id = Base+I+2;
            Post.FloorId = Floor.Id;
            Post.Floor = Floor.Floor;
            Post.Slot = 4+(Side+I*2)%4;
        }
        return Items;
    };
    auto Source = MakeSeats(1,25);
    FPiece Deck;
    Deck.Id = 29;
    Deck.FloorId = 25;
    Deck.Floor = Source[0].Floor;
    Deck.Kind = EPart::Deck;
    Deck.Slot = 1;
    Deck.LinkId = 28;
    Source.Add(Deck);
    FBlueprintDesign Design, Decoded;
    TArray<FPiece> Original;
    TArray<uint8> Bytes;
    int32 Primary = 0;
    if (!TestTrue(TEXT("只采集桥面，保存两柱真实间距，模板不含现场编号"),
        CaptureBlueprint(Source,{29},29,Design,Original,&Primary) == EPlacement::Ready &&
        Primary == 27 && !Design.Parts[0].HostId && !Design.Parts[0].LinkId && !Design.Parts[0].FloorId &&
        Design.Sockets.Num() == 2 && Design.Sockets[0].TopCm == FIntVector::ZeroValue &&
        Design.Sockets[1].TopCm == FIntVector(0,40,0) && Design.Sockets[1].Endpoint &&
        EncodeBlueprint(Design,Bytes) && DecodeBlueprint(Bytes,Decoded) &&
        Decoded.Sockets == Design.Sockets)) return false;

    FConstructionPlan Plan;
    UWorld* Scene = UWorld::CreateWorld(EWorldType::Game,false);
    if (!TestNotNull(TEXT("多接点施工测试世界"),Scene)) return false;
    ON_SCOPE_EXIT { Scene->DestroyWorld(false); };
    const FGHWallCatalog Walls{};
    for (int32 Turn = 0; Turn < 4; ++Turn)
    for (bool bMirror : {false,true})
    {
        const int32 Side = (Turn+(bMirror ? 3 : 1))%4;
        const auto Seats = MakeSeats(Side,76);
        if (!TestTrue(TEXT("旋转与镜像后两个真实柱头接入板底，跨根载荷校验通过"),
            PlanBlueprint(*Scene,Walls,Seats,Decoded,Seats[2],Turn,bMirror,nullptr,Plan) == EPlacement::Ready &&
            Plan.Added.Num() == 1 && Plan.Added[0].FloorId == 76 && Plan.Added[0].Slot == Side &&
            Plan.Added[0].LinkId == 79 && Seats[2].Supports(Plan.Added[0]) && Seats[3].Supports(Plan.Added[0]) &&
            Plan.Added[0].Pose().GetLocation().Equals(Seats[0].Floor.TransformPosition(
                FVector(200*Axis[Side].X,200*Axis[Side].Y,310)),.01))) return false;
    }

    auto Missing = MakeSeats(1,76);
    Missing[3].Floor.AddToTranslation(Missing[3].Floor.TransformVectorNoScale(FVector(0,0,1)));
    TestTrue(TEXT("远端错高 1 cm 不替换邻近支座，不留扣料或可提交成员"),
        PlanBlueprint(*Scene,Walls,Missing,Decoded,Missing[2],0,false,nullptr,Plan) == EPlacement::NeedSupport &&
        Plan.Added.IsEmpty() && !Plan.Cost.HasCharge());
    Missing.Pop();
    TestTrue(TEXT("少柱直接拒绝"), Expand(Missing,Decoded,Missing[2],0,false,nullptr,Plan) == EPlacement::NeedSupport);
    auto Corrupt = Design;
    Corrupt.Sockets[1].Port = 1;
    TestFalse(TEXT("两端不能映射同一支座"),EncodeBlueprint(Corrupt,Bytes));
    Corrupt = Design;
    Corrupt.Sockets[1].TopCm.Y = 39;
    TestFalse(TEXT("桥板变更端距拒绝"),EncodeBlueprint(Corrupt,Bytes));
    Corrupt = Design;
    Corrupt.Sockets[1].Member = 2;
    TestFalse(TEXT("外接成员越界拒绝"),EncodeBlueprint(Corrupt,Bytes));
    FBuildSite Site;
    Site.Built = Original;
    if (!TestTrue(TEXT("原址锁定旧近柱"),LockBridgeSeats(Site,Source) && Site.BridgeSeats.FindRef(1) == 27))
        return false;
    auto SiteWorld = Source;
    SiteWorld.Pop();
    TestTrue(TEXT("原柱均在可补回桥板"),Expand(SiteWorld,{},FPiece{},0,false,&Site,Plan) == EPlacement::Ready);
    SiteWorld[2].Id = 30;
    TestTrue(TEXT("近柱同位置新编号不能冒领"),
        Expand(SiteWorld,{},FPiece{},0,false,&Site,Plan) == EPlacement::NeedSupport && Plan.Added.IsEmpty());

    FBuildSite Deferred;
    Deferred.Id = FGuid::NewGuid();
    Deferred.Built = {Source[2],Source[3],Source[4]};
    for (int32 I = 0; I < Deferred.Built.Num(); ++I) Deferred.Built[I].Id = -(I+1);
    Deferred.Built[2].LinkId = -2;
    TestTrue(TEXT("两根柱均待后续分区施工时，原址按负序号锁定近端和远端"),
        LockBridgeSeats(Deferred,{Source[0],Source[1]}) && Deferred.BridgeSeats.FindRef(3) == -1 &&
        PrepareSite(Deferred,Bytes) && Expand({Source[0],Source[1]},{},{},0,false,&Deferred,Plan)
            == EPlacement::Ready && Plan.Added.Num() == 3 && Plan.Added.Last().LinkId == 28 &&
        Plan.Added[0].Supports(Plan.Added[2]) && Plan.Added[1].Supports(Plan.Added[2]));
    Deferred.Built[2].LinkId = -4;
    TestTrue(TEXT("延迟远端指向不存在的成员时拒绝覆盖原址"),
        !LockBridgeSeats(Deferred,{Source[0],Source[1]}) && Deferred.BridgeSeats.FindRef(3) == -1);

    const auto Target = MakeSeats(1,104);
    if (!TestTrue(TEXT("连柱带板采集，两个外端转移到两块地基，桥板改为内部双端"),
        CaptureBlueprint(Source,{29,28,27},29,Design,Original,&Primary) == EPlacement::Ready &&
        Primary == 25 && Design.Sockets.Num() == 2 &&
        EncodeBlueprint(Design,Bytes) && DecodeBlueprint(Bytes,Decoded) &&
        Expand({Target[0],Target[1]},Decoded,Target[0],0,false,nullptr,Plan) == EPlacement::Ready &&
        Plan.Added.Num() == 3 && Plan.Added[0].Supports(Plan.Added[2]) &&
        Plan.Added[1].Supports(Plan.Added[2]))) return false;

    // 以两根来自不同根的拼装杆作外端，存下横杆，再把新实例各自的子件接到两个根上。
    auto Frame = MakeSeats(0,32);
    for (int32 I = 0; I < 2; ++I)
    {
        auto& Rod = Frame[I+2];
        Rod.Kind = EPart::Module;
        Rod.Slot = 0;
        Rod.HostId = Rod.FloorId;
        Rod.LocalCm = FIntVector(I ? -180 : 180,0,50);
        Rod.Spec.Shape = EGHShape::Rod1;
        Rod.Spec.Material = 1;
    }
    auto Bar = Frame[2];
    Bar.Id = 36;
    Bar.Spec.Shape = EGHShape::Bar1;
    Bar.HostId = 34;
    Bar.LinkId = 35;
    Bar.LocalCm = FIntVector(200,0,110);
    Frame.Add(Bar);
    if (!TestTrue(TEXT("拼装梁保留跨根主副两端"),
        CaptureBlueprint(Frame,{36},36,Design,Original) == EPlacement::Ready &&
        Design.Sockets.Num() == 2 && EncodeBlueprint(Design,Bytes) && DecodeBlueprint(Bytes,Decoded))) return false;
    Frame.Pop();
    if (!TestTrue(TEXT("跨根拼装梁同时接触两端，按一根计费"),
        PlanBlueprint(*Scene,Walls,Frame,Decoded,Frame[2],0,false,nullptr,Plan) == EPlacement::Ready &&
        Plan.Added.Num() == 1 && Plan.Added[0].HostId == 34 && Plan.Added[0].LinkId == 35 &&
        Plan.Added[0].LocalCm == Bar.LocalCm && Plan.Cost.Required(GH::Inventory::Wood) == 1)) return false;
    auto Rods = Frame;
    Rods.Add(Bar);
    if (!TestTrue(TEXT("多根杆架保留各杆件自己的根和共同横梁"),
        CaptureBlueprint(Rods,{34,35,36},34,Design,Original) == EPlacement::Ready &&
        Expand({Frame[0],Frame[1]},Design,Frame[0],0,false,nullptr,Plan) == EPlacement::Ready &&
        Plan.Added.Num() == 3 && Plan.Added[0].FloorId == 32 && Plan.Added[1].FloorId == 33 &&
        Plan.Added[1].LocalCm == Frame[3].LocalCm && Plan.Added[0].Supports(Plan.Added[2]) &&
        Plan.Added[1].Supports(Plan.Added[2]))) return false;
    // 三根柱都须接到同一根横梁。分别将第三根柱视为外接端和设计内件。
    {
        auto Plinth = Frame[0];
        Plinth.Id = Plinth.FloorId = 300;
        TArray<FPiece> SceneParts{Plinth};
        for (int32 I = 0; I < 3; ++I)
        {
            auto& Support = SceneParts.Add_GetRef(Frame[2]);
            Support.Id = 301+I;
            Support.HostId = Support.FloorId = 300;
            Support.LocalCm.X = (I-1)*40;
        }
        auto Span = Bar;
        Span.Id = 304;
        Span.FloorId = 300;
        Span.HostId = 301;
        Span.LinkId = 302;
        Span.ExtraSupports = {303};
        Span.LocalCm.X = 0;
        SceneParts.Add(Span);
        FBlueprintDesign External, Mixed, Internal;
        TArray<FPiece> Frozen;
        if (!TestTrue(TEXT("单件三端独立保存，第三端只含相对坐标"),
            CaptureBlueprint(SceneParts,{304},304,External,Frozen) == EPlacement::Ready &&
            External.Sockets.Num() == 3 && External.Sockets[2].Endpoint == 2 &&
            External.Sockets[2].TopCm == FIntVector(80,0,0) &&
            External.Parts[0].ExtraSupports == TArray<int32>{0} &&
            EncodeBlueprint(External,Bytes) && DecodeBlueprint(Bytes,Decoded) &&
            Decoded.Sockets == External.Sockets && Decoded.Parts[0].ExtraSupports == TArray<int32>{0}))
            return false;
        FBuildSite Recorded;
        Recorded.Id = FGuid::NewGuid();
        Recorded.Built = Frozen;
        if (!TestTrue(TEXT("独立柱与横梁混合采集，外接和内部第三端分开重映射"),
            PrepareSite(Recorded,Bytes) && Recorded.Built[0].ExtraSupports == TArray<int32>{303} &&
            CaptureBlueprint(SceneParts,{304,303},304,Mixed,Frozen) == EPlacement::Ready &&
            Mixed.Parts[1].ExtraSupports == TArray<int32>{1} &&
            EncodeBlueprint(Mixed,Bytes) && DecodeBlueprint(Bytes,Mixed) &&
            Expand({SceneParts[0],SceneParts[1],SceneParts[2]},Mixed,SceneParts[1],0,false,nullptr,Plan)
                == EPlacement::Ready && Plan.Added.Num() == 2 && SameMember(Plan.Added[1],Span)))
            return false;
        if (!TestTrue(TEXT("全选时由拓扑排序先写入所有柱子，再写入横梁"),
            CaptureBlueprint(SceneParts,{304,300,302,303,301},300,Internal,Frozen) == EPlacement::Ready &&
            Internal.Parts.Last().ExtraSupports == TArray<int32>{4} && Internal.Sockets.IsEmpty()))
            return false;
        int32 Group = 0;
        FBlueprintDesign Reusable;
        if (!TestTrue(TEXT("提取三端梁替换回原位置，接点和其他子件不变"),
            Assembly::Group(Internal,{5},Group) == EPlacement::Ready &&
            Assembly::Extract(Internal,Group,Reusable) == EPlacement::Ready &&
            Reusable.Sockets == External.Sockets &&
            Assembly::Replace(Internal,Group,Reusable) == EPlacement::Ready &&
            Internal.Parts.Last().ExtraSupports == TArray<int32>{4})) return false;
        SceneParts.Pop();
        if (!TestTrue(TEXT("三端实际承重通过且只计一根梁"),
            PlanBlueprint(*Scene,Walls,SceneParts,External,SceneParts[1],0,false,nullptr,Plan)
                == EPlacement::Ready && Plan.Added.Num() == 1 && SameMember(Plan.Added[0],Span) &&
            Plan.Cost.Required(GH::Inventory::Wood) == 1)) return false;
        TestTrue(TEXT("反向旋转重接三个柱头"),
            Expand(SceneParts,External,SceneParts[3],2,true,nullptr,Plan) == EPlacement::Ready &&
            Plan.Added[0].HostId == 303 && Plan.Added[0].LinkId == 302 &&
            Plan.Added[0].ExtraSupports == TArray<int32>{301});
        FIntPoint End;
        FBlueprintDesign Repeated;
        const FVector Eye = Plinth.Floor.TransformPosition(FVector(-40,0,400));
        const auto Ray = [&](double X) {
            return (Plinth.Floor.TransformPosition(FVector(X,0,100))-Eye).GetSafeNormal();
        };
        TestTrue(TEXT("镜像拖建保留各份外接编号和第三内端的偏移"),
            RepeatAssembly(Mixed,SceneParts[1],0,true,Eye,Ray(-40),Ray(60),End,Repeated) == EPlacement::Ready &&
            Repeated.Parts.Num() == 4 && Repeated.Parts[3].ExtraSupports == TArray<int32>{3});
        auto Bad = External;
        Bad.Sockets[2].Endpoint = 1;
        TestFalse(TEXT("重复端号拒绝"),EncodeBlueprint(Bad,Bytes));
        Bad = External;
        Bad.Sockets.Pop();
        TestFalse(TEXT("第三端丢失拒绝"),EncodeBlueprint(Bad,Bytes));
        Bad = Internal;
        Bad.Parts[4].ExtraSupports[0] = Bad.Parts[4].LinkId;
        TestFalse(TEXT("同一柱不能重复计入承重"),EncodeBlueprint(Bad,Bytes));
        SceneParts[3].LocalCm.X += 1;
        TestTrue(TEXT("第三柱错位一厘米整笔拒绝"),
            Expand(SceneParts,External,SceneParts[1],0,false,nullptr,Plan) == EPlacement::NeedSupport &&
            Plan.Added.IsEmpty() && !Plan.Cost.HasCharge());
        --SceneParts[3].LocalCm.X;
        SceneParts[3].Id = 305;
        TestTrue(TEXT("同位置新柱不能冒领第三接点的原址身份"),
            Expand(SceneParts,{},{},0,false,&Recorded,Plan) == EPlacement::NeedSupport);
    }
    Frame[3].bRemoved = true;
    TestTrue(TEXT("拆除外端预览失败并清空前一次报价"),
        PlanBlueprint(*Scene,Walls,Frame,Decoded,Frame[2],0,false,nullptr,Plan) == EPlacement::NeedSupport &&
        Plan.Added.IsEmpty() && !Plan.Cost.HasCharge());

    // 两个地面件共面但间距不是 4 m，第二个再高一阶，保留各自的地面基准。
    auto A = Frame[2];
    A.Id = A.FloorId = 90;
    A.HostId = 0;
    A.LocalCm = FIntVector(0,0,50);
    auto B = A;
    B.Id = B.FloorId = 91;
    B.Floor.AddToTranslation(A.Floor.TransformVectorNoScale(FVector(307,28,20)));
    auto Child = B;
    Child.Id = 92;
    Child.HostId = 91;
    Child.LocalCm.Z = 150;
    if (!TestTrue(TEXT("地面模块根按厘米编码，子件保持对原根的居中定位"),
        CaptureBlueprint({A,B,Child},{92,91,90},90,Design,Original) == EPlacement::Ready &&
        EncodeBlueprint(Design,Bytes) && DecodeBlueprint(Bytes,Decoded) &&
        Decoded.Parts[1].Floor.GetLocation() == FVector(307,28,20) &&
        Expand({},Decoded,Target[0],1,true,nullptr,Plan) == EPlacement::Ready &&
        Plan.Added.Num() == 3 && Plan.Added[0].GroundModule() && Plan.Added[1].GroundModule() &&
        Plan.Added[1].Floor.GetLocation().Equals(Target[0].Floor.TransformPosition(FVector(28,307,20)),.01) &&
        Plan.Added[2].HostId == Plan.Added[1].Id && Plan.Added[2].Floor.Equals(Plan.Added[1].Floor))) return false;
    Decoded.Parts[2].Floor.AddToTranslation(FVector(0,0,1));
    TestFalse(TEXT("伪造子件独立基准拒绝"),EncodeBlueprint(Decoded,Bytes));
    Decoded.Parts[2].Floor = Decoded.Parts[1].Floor;
    Decoded.Parts[2].Floor.SetScale3D(FVector(1.,1.000001,1.));
    TestFalse(TEXT("模板不能藏入编码时会丢弃的子件缩放"),EncodeBlueprint(Decoded,Bytes));
    // 两个地面件各自接地，横梁跨根。补建有外部存活根时也必须正确重映射已拆端。
    B.Floor = A.Floor;
    B.Floor.AddToTranslation(A.Floor.TransformVectorNoScale(FVector(40,0,0)));
    auto Top = Bar;
    Top.Id = 92;
    Top.FloorId = Top.HostId = A.Id;
    Top.Floor = A.Floor;
    Top.LinkId = B.Id;
    Top.LocalCm.X = 20;
    A.AssemblyPath = B.AssemblyPath = {90,1};
    Top.AssemblyPath = {90,1,2};
    if (!TestTrue(TEXT("地面双端组合重新采集，保留层级和接触"),
        CaptureBlueprint({A,B,Top},{92,91,90},92,Design,Original) == EPlacement::Ready &&
        Design.Groups.Num() == 2 && Design.Parts[2].HostId == 1 && Design.Parts[2].LinkId == 2 &&
        EncodeBlueprint(Design,Bytes) && DecodeBlueprint(Bytes,Decoded) &&
        Expand({},Decoded,Target[0],3,true,nullptr,Plan) == EPlacement::Ready &&
        Plan.Built[0].Supports(Plan.Built[2]) && Plan.Built[1].Supports(Plan.Built[2]))) return false;
    FBuildSite GroundSite;
    GroundSite.Id = FGuid::NewGuid();
    GroundSite.Built = Original;
    auto MissingRoot = A;
    MissingRoot.bRemoved = true;
    Top.bRemoved = true;
    if (!TestTrue(TEXT("原址保留右侧地面件，补回左侧根和双端横梁"),
        PrepareSite(GroundSite,Bytes) && Expand({MissingRoot,B,Top},{},{},0,false,&GroundSite,Plan) == EPlacement::Ready &&
        Plan.Added.Num() == 2 && Plan.Added[0].GroundModule() && Plan.Added[0].Id == 93 &&
        Plan.Added[1].FloorId == 93 && Plan.Added[1].HostId == 93 && Plan.Added[1].LinkId == 91 &&
        Plan.Added[0].Supports(Plan.Added[1]) && B.Supports(Plan.Added[1]))) return false;
    ApplyGroups({},&GroundSite,Plan);
    TestTrue(TEXT("补建后身份变化，嵌套路径保持不变"),
        Plan.Added[0].AssemblyPath == A.AssemblyPath && Plan.Added[1].AssemblyPath == Top.AssemblyPath);
    // 从真实贴面计算开始，切换同一选择的采集边界。只选上板时保留可复用的单点基准。
    FPiece Tile;
    Tile.Kind = EPart::Module;
    Tile.Id = Tile.FloorId = 200;
    Tile.Floor = A.Floor;
    Tile.Spec.Shape = EGHShape::Tile1;
    Tile.Spec.Material = Block::Wood;
    Tile.LocalCm.Z = 10;
    FPiece Plate;
    Plate.Spec = Tile.Spec;
    Plate.Id = 201;
    if (!TestTrue(TEXT("独立地面板顶贴面，上板单独保存再贴回原处"),
        Module::Fit(Tile,Tile.Floor.TransformPosition(FVector(0,0,20)),Tile.Floor.GetUnitAxis(EAxis::Z),0,Plate)
            == EPlacement::Ready && Plate.LocalCm == FIntVector(0,0,30) &&
        CaptureBlueprint({Tile,Plate},{201},201,Design,Original,&Primary) == EPlacement::Ready &&
        Primary == 200 && Design.Parts[0].LocalCm == FIntVector(0,0,10) &&
        PlanBlueprint(*Scene,Walls,{Tile},Design,Tile,0,false,nullptr,Plan) == EPlacement::Ready &&
        SameMember(Plate,Plan.Added[0]))) return false;
    auto Floating = Plate;
    ++Floating.LocalCm.Z;
    TestTrue(TEXT("离开原支撑 1 cm 后不得捕获，保留上一次有效设计"),
        CaptureBlueprint({Tile,Floating},{201},201,Design,Original) == EPlacement::NeedSupport &&
        Original.Num() == 1 && Original[0].LocalCm == Plate.LocalCm && Design.Parts.Num() == 1);
    if (!TestTrue(TEXT("以贴面件为基准重采完整地面根"),
        CaptureBlueprint({Tile,Plate},{201,200},201,Design,Original,&Primary) == EPlacement::Ready &&
        !Primary && Design.Parts[0].GroundModule() && Design.Parts[1].HostId == 1)) return false;
    Design.Groups = {{0,{1}},{1,{2}}};
    Design.Parts[1].Spec.Material = Block::Stone;
    TestTrue(TEXT("现场嵌套换料保留根身份、变更贴面件并只收石料"),
        PlanRefit(*Scene,{Tile,Plate},Design,{200,201},200,2,Plan) == EPlacement::Ready &&
        Plan.Kept.Num() == 1 && Plan.Kept[0].Id == 200 && Plan.Kept[0].AssemblyPath == TArray<int32>{-3,1} &&
        Plan.Retired == TArray<int32>{1} && Plan.Added.Num() == 1 && Plan.Added[0].Id == 202 &&
        Plan.Added[0].AssemblyPath == TArray<int32>{-3,1,2} && Tile.Supports(Plan.Added[0]) &&
        Plan.Cost.Required(GH::Inventory::Stone) == 1 && !Plan.Cost.Required(GH::Inventory::Wood));
    return true;
}
#endif
