#include "Building/GHAssemblyGroups.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Building/GHAssemblyRefit.h"
#include "Building/GHBuildingSync.h"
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
        P.LocalCm = FIntVector(I*20,0,10);
        P.Spec.Shape = EGHShape::Cube;
        P.Spec.Material = 1;
    }
    auto Built = Design.Parts;
    Built[0].AssemblyPath = {42,1};
    Built[1].AssemblyPath = {42,1,2};
    Built[2].AssemblyPath = {52,1};
    Built[3].AssemblyPath = {52,1,2};
    const int32 Indices[] = {0,1,2,3};
    if (!TestTrue(TEXT("两个同图实例合并后各自保留内层"),
        CaptureGroups(Built,Indices,Design) == EPlacement::Ready && Design.Groups.Num() == 6 &&
        Design.Groups[2].Parent == 2 && Design.Groups[5].Parent == 5)) return false;
    AssignGroups(Design,94,Built);
    FBlueprintDesign Again;
    Again.Parts = Design.Parts;
    TestTrue(TEXT("重采同一个实例不会再包一层"),
        CaptureGroups(Built,Indices,Again) == EPlacement::Ready && Again.Groups == Design.Groups);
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
    Wire.Kind = EPart::Module;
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
    // 未选择的承重件只提供外部接触，编辑区域不会把它收入设计。
    FPiece Root;
    Root.Id = Root.FloorId = 1;
    Root.Kind = EPart::Module;
    Root.Spec.Shape = EGHShape::Rod1;
    Root.Spec.Material = 1;
    Root.Rotation = 2;
    // 外部横杆的侧面格心覆盖两件的原位（-10、10）及平移后的 30 厘米处。
    Root.LocalCm = FIntVector(10,0,10);
    auto Left = Root;
    Left.Id = 2;
    Left.HostId = 1;
    Left.Rotation = 0;
    Left.Spec.Shape = EGHShape::Cube;
    Left.LocalCm = FIntVector(-10,0,30);
    auto Right = Left;
    Right.Id = 3;
    Right.LocalCm.X = 10;
    Root.Contacts = 1;
    TArray<FPiece> Parts{Root,Left,Right};
    FBlueprintDesign Design;
    if (!TestTrue(TEXT("现场选取不带外部编号"),
        CaptureBlueprint(Parts,{2,3},2,Design) == EPlacement::Ready &&
        Design.Parts[0].FloorId == 0 && Design.Parts[1].HostId == 0)) return false;
    Design.Groups = {{0,{1}},{1,{2}}};
    FConstructionPlan Plan;
    TArray<int32> Stock;
    Stock.Init(0,GH::Stock::SlotCount);
    auto Refit = [&](int32 Revision){return PlanRefit(*Scene,Parts,Design,{2,3},2,Revision,Stock,Plan);};
    if (!TestTrue(TEXT("原地分组保留实例和损伤，不扣料"),Refit(3) == EPlacement::Ready &&
        Plan.Kept.Num() == 2 && Plan.Added.IsEmpty() && Plan.Retired.IsEmpty() &&
        !Plan.Cost.HasCharge() && Plan.BlueprintDraft.Num() == 2 &&
        Plan.BlueprintDraft[1].AssemblyPath == TArray<int32>{-4,1,2})) return false;
    Design.Parts[1].Spec.Material = 2;
    TestTrue(TEXT("换材缺少成品保留上次计划"),Refit(4) == EPlacement::Shortage && !Plan.Cost.HasCharge());
    Stock[GH::Stock::Index(2,EGHShape::Cube)] = 1;
    if (!TestTrue(TEXT("换材扣新成品，旧件按原料返回"),
        Refit(4) == EPlacement::Ready && Plan.Added.Num() == 1 && Plan.Retired == TArray<int32>{2} &&
        Plan.Cost.Required(GH::Stock::Index(2,EGHShape::Cube)) == 1 &&
        Plan.Cost.Returns[GH::Inventory::Wood] > 0)) return false;
    Stock[GH::Stock::Index(2,EGHShape::Cube)] = 0;
    Stock[GH::Stock::Index(2,EGHShape::Rod1)] = 1;
    if (!TestTrue(TEXT("换材可从较长的同材质毛坯截出原尺寸"),
        Refit(4) == EPlacement::Ready && Plan.Added.Num() == 1 &&
        Plan.Cost.Required(GH::Stock::Index(2,EGHShape::Rod1)) == 1 &&
        Plan.Added[0].Spec.Shape == EGHShape::Rod1 && Plan.Added[0].Spec.EndCm == 20. &&
        Plan.BlueprintDraft.Num() == 2 && Plan.BlueprintDraft[1].Spec == Plan.Added[0].Spec)) return false;
    Design.Parts[1].Spec.Material = 1;
    Design.Parts[1].LocalCm.X += 20;
    if (!TestTrue(TEXT("平移完好原件复用一次"),Refit(4) == EPlacement::Ready &&
        !Plan.Cost.HasCharge() && Plan.Added.IsEmpty() && Plan.Retired.IsEmpty() &&
        Plan.Updated.Num() == 1 && Plan.Updated[0].Id == Right.Id)) return false;
    Parts[2].ModuleDamage = 1;
    if (!TestTrue(TEXT("同一成员平移后保留损伤与身份"),
        Refit(5) == EPlacement::Ready && Plan.Updated.Num() == 1 && Plan.Updated[0].Id == Right.Id &&
        Plan.Updated[0].ModuleDamage == 1 && !Plan.Cost.HasCharge())) return false;
    Parts[2].BrokenSupports.Add(1);
    TestTrue(TEXT("禁止移动复活断面，拒绝后原件和上次报价不变"),
        Refit(6) == EPlacement::Conflict && Plan.Updated.Num() == 1 && Parts[2].ModuleDamage == 1 &&
        !Plan.Cost.HasCharge());
    TestTrue(TEXT("版本耗尽拒绝"), Refit(MAX_int32) == EPlacement::Limit);

    // 两个各自接地的方块，右件提到左件上方。旧件已有损伤，仓内一根成品也没有。
    FPiece Foot;
    Foot.Kind = EPart::Module;
    Foot.Id = Foot.FloorId = 1;
    Foot.Contacts = 1;
    Foot.Spec.Shape = EGHShape::Cube;
    Foot.Spec.Material = 1;
    Foot.LocalCm.Z = 10;
    auto Neighbor = Foot;
    Neighbor.Id = Neighbor.FloorId = 2;
    Neighbor.HostId = 1;
    Neighbor.Floor.SetLocation(FVector(20,0,0));
    Neighbor.ModuleDamage = 2;
    Parts = {Foot,Neighbor};
    Stock.Init(0,GH::Stock::SlotCount);
    if (!TestTrue(TEXT("两根独立地脚可以同时编辑"),
        CaptureBlueprint(Parts,{1,2},1,Design) == EPlacement::Ready)) return false;
    Design.Parts[1].LocalCm += FIntVector(-20,0,20);
    if (!TestTrue(TEXT("地脚移到另一件上方时保留身份和损伤，空仓不换料"),
        PlanRefit(*Scene,Parts,Design,{1,2},1,6,Stock,Plan) == EPlacement::Ready &&
        Plan.Added.IsEmpty() && Plan.Retired.IsEmpty() && Plan.Updated.Num()==1 && !Plan.Cost.HasCharge() &&
        Plan.Updated[0].Id == 2 && Plan.Updated[0].ModuleDamage == 2 && !Plan.Updated[0].Contacts &&
        Plan.Updated[0].FloorId == 1 && Plan.Updated[0].Pose().GetLocation().Equals(FVector(0,0,30)) &&
        MayReanchor(Neighbor,Plan.Updated[0]))) return false;
    auto Middle = Plan.Updated[0];
    Parts[0].HostId = 2;
    Parts[1].HostId = 0;
    Parts[0].BrokenSupports = {2};
    TestTrue(TEXT("另一侧的断面也不能借移动复活"),
        PlanRefit(*Scene,Parts,Design,{1,2},1,6,Stock,Plan) == EPlacement::Conflict);

    Parts = {Foot,Neighbor};
    if (!TestTrue(TEXT("只选择右侧地脚"),
        CaptureBlueprint(Parts,{2},2,Design) == EPlacement::Ready)) return false;
    Design.Parts[0].LocalCm += FIntVector(-20,0,20);
    if (!TestTrue(TEXT("抬离地面后自动识别选区外的真实支座，仍沿用原件"),
        PlanRefit(*Scene,Parts,Design,{2},2,6,Stock,Plan) == EPlacement::Ready &&
        Plan.Added.IsEmpty() && Plan.Retired.IsEmpty() && Plan.Updated.Num() == 1 && !Plan.Cost.HasCharge() &&
        Plan.Updated[0].Id == 2 && Plan.Updated[0].ModuleDamage == 2 && Plan.Updated[0].FloorId == 1 &&
        Plan.Updated[0].Floor.Equals(Foot.Floor) && Plan.Updated[0].Pose().Equals(Middle.Pose()))) return false;
    Design.Parts[0].LocalCm.Z += 1;
    TestTrue(TEXT("抬高一厘米失去实面后禁止悬空，上次计划不变"),
        PlanRefit(*Scene,Parts,Design,{2},2,6,Stock,Plan) == EPlacement::NeedSupport &&
        Plan.Updated.Num() == 1 && Plan.Updated[0].Pose().Equals(Middle.Pose()));

    Middle.HostId = Foot.Id;
    Middle.ModuleDamage = 0;
    auto Top = Middle;
    Top.Id = 3;
    Top.HostId = Middle.Id;
    Top.LocalCm.Z = 50;
    Parts = {Foot,Middle,Top};
    if (!TestTrue(TEXT("保留首尾的草稿可以单独保存"),
        CaptureBlueprint(Parts,{1,3},1,Design) == EPlacement::Ready)) return false;
    TestTrue(TEXT("只删除中段仍预警顶端失去支撑，返料只算被删件"),
        PlanRefit(*Scene,Parts,Design,{1,2,3},1,7,Stock,Plan) == EPlacement::Ready &&
        Plan.bRisk && Plan.Problem == Top.Id && Plan.Added.IsEmpty() && Plan.Updated.IsEmpty() &&
        Plan.Retired == TArray<int32>{1} && Plan.Cost.Returns[GH::Inventory::Wood] == GH::Stock::UnitsPerItem);
    return true;
}
#endif
