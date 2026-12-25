#include "Building/GHAssemblyGroups.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Building/GHAssemblyRefit.h"
#include "Building/GHBuildingSync.h"
#include "Building/GHBlockTypes.h"
#include "Building/GHModulePlacement.h"
#include "Building/GHModuleGround.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHAssemblyGroupsTest, "GalaxyHaven.GameTools.AssemblyGroups",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext |
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHAssemblyGroupsTest::RunTest(const FString&)
{
    using namespace GH::Building;
    using namespace GH::Building::Blueprint;
    FBlueprintDesign Design;
    for (int32 I = 0; I < 4; ++I)
    {
        auto& P = Design.Parts.AddDefaulted_GetRef();
        P.Id = I+1;
        P.HostId = I;
        P.Kind = EPart::Module;
        P.LocalCm = FIntVector(I*100,0,10);
        P.Spec.Shape = EGHShape::Tile1;
        P.Spec.Material = Block::Wood;
    }
    auto Built = Design.Parts;
    Built[0].AssemblyPath = {42,1};
    Built[1].AssemblyPath = {42,1,2};
    Built[2].AssemblyPath = {52,1};
    Built[3].AssemblyPath = {52,1,2};
    if (!TestTrue(TEXT("两个同图实例合并后各自保留内层"),
        CaptureGroups(Built,Design) && Design.Groups.Num() == 6 &&
        Design.Groups[2].Parent == 2 && Design.Groups[5].Parent == 5)) return false;
    AssignGroups(Design,94,Built);
    FBlueprintDesign Again;
    Again.Parts = Design.Parts;
    TestTrue(TEXT("重采同一个实例不会再包一层"),
        CaptureGroups(Built,Again) && Again.Groups == Design.Groups);
    TArray<uint8> Data;
    FBlueprintDesign Read;
    if (!TestTrue(TEXT("嵌套路径可保存并恢复"),
        EncodeBlueprint(Design,Data) && DecodeBlueprint(Data,Read) && Read.Groups == Design.Groups)) return false;
    Data.Pop();
    TestTrue(TEXT("组成员截断不覆盖已有输出"), !DecodeBlueprint(Data,Read) && Read.Groups == Design.Groups);
    Read.Groups[0].Parent = 2;
    TestFalse(TEXT("父子环拒绝"), ValidGroups(Read));
    Read = Design;
    Read.Groups[0].Members.Add(1);
    TestFalse(TEXT("一个成员不能有两个父组"), ValidGroups(Read));
    Read.Groups.Reset();
    constexpr int32 Levels = 4096;
    for (int32 I = 0; I < Levels; ++I) Read.Groups.Add(FAssemblyGroup{I,{}});
    Read.Groups.Last().Members.Add(1);
    if (!TestTrue(TEXT("深层单链保存和展开"), EncodeBlueprint(Read,Data) && DecodeBlueprint(Data,Again) &&
        Again.Groups == Read.Groups)) return false;
    AssignGroups(Again,48,Built);
    if (!TestTrue(TEXT("迭代展开全部祖先"),Built[0].AssemblyPath.Num() == Levels+1 &&
        Built[0].AssemblyPath.Last() == Levels)) return false;
    Read.Groups[Levels/2].Parent = Levels;
    TestFalse(TEXT("深层回指仍拒绝"), ValidGroups(Read));

    // 同一件的祖先、额外接点和断边可能同时跨页，收齐后才发布。
    FGHPlacedPart Wire;
    Wire.Id = 9000;
    Wire.Kind = uint8(EPart::Module);
    Wire.AssemblyPath = Built[0].AssemblyPath;
    for (int32 I = 0; I < PageWords+5; ++I) Wire.ExtraSupports.Add(I+3);
    Wire.BrokenSupports = {4,6};
    TArray<FGHPlacedPart> Outgoing{Wire};
    FInbox Inbox;
    int32 Offset = 0, Position = 0;
    for (int32 I = 0; I < 4; ++I)
    {
        FGHBuildingPage Page;
        Page.Revision = 1;
        FillBuildingPage(Page, Outgoing, PageSize, Offset, Position);
        if (I == 1)
        {
            auto Bad = Page;
            ++Bad.WordOffset;
            TestTrue(TEXT("长路径的错页不能污染收件箱"),Inbox.Append(Bad) == EPage::Invalid && Inbox.Records.IsEmpty());
        }
        if (!TestTrue(TEXT("路径与接点分片"),Inbox.Append(Page) == (I == 3 ? EPage::Complete : EPage::More))) return false;
    }
    TestTrue(TEXT("路径与接点完整恢复"),Inbox.Records.Num() == 1 && Outgoing[0].AssemblyPath == Wire.AssemblyPath &&
        Inbox.Records[0].AssemblyPath == Wire.AssemblyPath && Inbox.Records[0].ExtraSupports == Wire.ExtraSupports &&
        Inbox.Records[0].BrokenSupports == Wire.BrokenSupports);
    TestFalse(TEXT("非法复制路径拒绝"), ValidPath(TArray<int32>{42,2,2}));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHAssemblyRefitTest, "GalaxyHaven.GameTools.AssemblyRefit",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext |
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHAssemblyRefitTest::RunTest(const FString&)
{
    using namespace GH::Building;
    using namespace GH::Building::Blueprint;
    UWorld* Scene = UWorld::CreateWorld(EWorldType::Game,false);
    if (!TestNotNull(TEXT("测试世界"),Scene)) return false;
    ON_SCOPE_EXIT { Scene->DestroyWorld(false); };
    FPiece Floor;
    Floor.Id = Floor.FloorId = 1;
    auto Left = Floor;
    Left.Kind = EPart::Module;
    Left.Id = 2;
    Left.HostId = 1;
    Left.Spec.Shape = EGHShape::Tile1;
    Left.Spec.Material = Block::Wood;
    Left.LocalCm = FIntVector(-50,0,10);
    auto Right = Left;
    Right.Id = 3;
    Right.LocalCm.X = 50;
    TArray<FPiece> Parts{Floor,Left,Right};
    auto Top = Left;
    Top.Id = 4;
    Top.HostId = 2;
    Top.LocalCm = FIntVector(0,0,30);
    Module::AutoLink(Parts,Top);
    TestTrue(TEXT("跨两块板放置会自动接上另一块板"), Top.LinkId == 3);
    // 稀疏现场只量副端查找和邻件贴边，不计入地形射线、承重和场景同步。
    TArray<FPiece> Neighborhood = Parts;
    for (int32 I = 4; I <= 1024; ++I)
    {
        auto& Remote = Neighborhood.Add_GetRef(Left);
        Remote.Id = Remote.FloorId = I;
        Remote.HostId = 0;
        Remote.LocalCm.X = 0;
        Remote.Floor.SetLocation(FVector(100.*I,0.,0.));
    }
    TArray<double> Times;
    for (int32 I = -32; I < 501; ++I)
    {
        auto Beam = Top;
        Beam.Id = 1024+1;
        Beam.LinkId = 0;
        auto NewFloor = Neighborhood.Last();
        NewFloor.FloorId = ++NewFloor.Id;
        NewFloor.Floor.AddToTranslation(FVector(101.,0.,0.));
        const double Start = FPlatformTime::Seconds();
        Module::AutoLink(Neighborhood,Beam);
        Module::AlignGround(Neighborhood,NewFloor);
        const double Us = (FPlatformTime::Seconds()-Start)*1.e6;
        if (Beam.LinkId != 3 || NewFloor.Floor.GetLocation().X != 100.*NewFloor.Id)
        {
            AddError(TEXT("稀疏现场对齐或副端匹配不稳定"));
            return false;
        }
        if (I >= 0) Times.Add(Us);
    }
    Times.Sort();
    UE_LOG(LogTemp,Display,TEXT("AssemblyFit members=1024 samples=501 p50_us=%.3f p95_us=%.3f"),Times[250],Times[475]);
    FBlueprintDesign Design;
    TArray<FPiece> Source;
    if (!TestTrue(TEXT("采集原件"), CaptureBlueprint(Parts,{2,3},2,Design,Source) == EPlacement::Ready))
        return false;
    Design.Groups = {{0,{1}},{1,{2}}};
    Design.Parts[1].Spec.Material = Block::Stone;
    FConstructionPlan Plan;
    const auto Refit = [&](int32 Revision){ return PlanRefit(*Scene,Parts,Design,{2,3},2,Revision,Plan); };
    if (!TestTrue(TEXT("更换一个子件只付该件费用，兄弟身份不变"),
        Refit(3) == EPlacement::Ready && Plan.Kept.Num() == 1 && Plan.Kept[0].Id == Source[0].Id &&
        Plan.Retired.Num() == 1 && Parts[Plan.Retired[0]].Id == Source[1].Id &&
        Plan.Added.Num() == 1 && Plan.Added[0].AssemblyPath == TArray<int32>{-4,1,2} &&
        Plan.Cost.Required(GH::Inventory::Stone) == 1 && !Plan.Cost.Required(GH::Inventory::Wood))) return false;
    Design.Parts[1].Spec.Material = Block::Wood;
    Design.Parts[1].LocalCm.Y += 100;
    TestTrue(TEXT("移动完好原件可以复用"),Refit(4) == EPlacement::Ready && !Plan.Cost.HasCharge());
    const auto Previous = Plan.Built;
    Parts.Add(Top);
    TestTrue(TEXT("外部件依赖已移动成员时整笔拒绝，保留上次预览"),
        Refit(5) == EPlacement::Conflict && Plan.Built.Num() == 2 &&
        Plan.Built[1].AssemblyPath == Previous[1].AssemblyPath && Parts[2].Fixed());
    TestTrue(TEXT("版本耗尽拒绝"), Refit(MAX_int32) == EPlacement::Limit);
    return true;
}
#endif
