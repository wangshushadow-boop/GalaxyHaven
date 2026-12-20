#include "Building/GHHomeBuilding.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHDrillShapeTest, "GalaxyHaven.Chart.StructureDrill",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext |
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHDrillShapeTest::RunTest(const FString&)
{
    using namespace GH::Building;
    FPiece Floor;
    Floor.FloorId = Floor.Id = 1;
    const FVector Top(0,0,Floor.Extent().Z);
    const double Mass = Floor.MassKg();
    TestFalse(TEXT("未命中不能改形"),Floor.CutLocal(Top + FVector(1000,0,0),60.));
    TestTrue(TEXT("完整地基仍使用原碰撞"),!Floor.Drill.Edited() && Floor.CollisionBoxes().Num() == 1);
    TestTrue(TEXT("首刀只去掉地基上表面"),Floor.CutLocal(Top,60.) && Floor.Drill.Valid() &&
        Floor.Drill.Connected() && Floor.HasFooting(4) && Floor.MassKg() < Mass);
    const auto Last = Floor.Drill;
    TestFalse(TEXT("重复切削同一空区无效"),Floor.CutLocal(Top,60.));
    TestTrue(TEXT("空刀不改变形状"),Floor.Drill == Last);
    TestTrue(TEXT("沿命中点继续钻穿，仅中部支点失效"),Floor.CutLocal(FVector(0,0,-10),60.) &&
        !Floor.HasFooting(4) && Floor.Contacts == (0x1ff ^ (1<<4)) && Floor.MassKg() > 0.);
    for (const auto& Box : Floor.Drill.Boxes)
        TestFalse(TEXT("剩余碰撞不得挡住洞口"),Box.IsInsideOrOn(FVector::ZeroVector));

    FPiece Post, Roof;
    Post.Id = 2;
    Roof.Id = 3;
    Post.FloorId = Roof.FloorId = 1;
    Post.Kind = EPart::Post;
    Roof.Kind = EPart::Roof;
    TestTrue(TEXT("完整立柱可承重"),Post.Supports(Roof));
    TestTrue(TEXT("柱身截断后仅保留两段，不能隔空承重"),
        Post.CutLocal(FVector(Post.Extent().X,0,0),80.) && Post.CollisionBoxes().Num() == 2 &&
        !Post.Drill.Connected() && !Post.Supports(Roof));
    FPiece Decor;
    Decor.Kind = EPart::Decor;
    TestTrue(TEXT("最大档也不能整件删除摆件"),Decor.CutLocal(FVector(0,0,Decor.Extent().Z),100.) &&
        Decor.Drill.Edited() && Decor.Drill.Remaining > 0.f);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHBuildingSupportTest, "GalaxyHaven.Chart.Structure",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext |
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHBuildingSupportTest::RunTest(const FString&)
{
    using namespace GH::Building;
    const FTransform Floor(FQuat(FVector::RightVector, 1.9), FVector(1500,0,95500));
    TArray<FPiece> Pieces;
    const auto Add = [&](EPart Kind, int32 Slot = 0)
    {
        auto& P = Pieces.AddDefaulted_GetRef();
        P.Id = Pieces.Num();
        P.FloorId = 1;
        P.Floor = Floor;
        P.Kind = Kind;
        P.Slot = Slot;
    };
    Add(EPart::Foundation);
    Add(EPart::Post,0);
    Add(EPart::Post,2);
    Add(EPart::Roof);
    TestTrue(TEXT("两根对角柱分担屋顶自重"), Failures(Pieces,Floor).IsEmpty());
    Pieces[2].bRemoved = true;
    const auto Broken = Failures(Pieces,Floor);
    TestTrue(TEXT("单柱悬挑超过接头弯矩限值"), Broken.Num() == 1 && Broken.Contains(3));
    TestTrue(TEXT("试算不改变构件状态"), Pieces[3].Fixed());
    Pieces[2].bRemoved = false;
    Add(EPart::Beam,0);
    Add(EPart::Beam,2);
    TestTrue(TEXT("加梁后支撑充足"), Failures(Pieces,Floor).IsEmpty());
    Pieces[0].Contacts = 0x1ff ^ (1 << 4);
    TestTrue(TEXT("挖空正中但外围岩土仍能承重"), Failures(Pieces,Floor).IsEmpty());
    Pieces[0].Contacts = 0x7;
    TestEqual(TEXT("仅剩一边接触时整组失稳"), Failures(Pieces,Floor).Num(),6);
    Pieces[0].Contacts = 0x1ff;
    Pieces[1].bRemoved = true;
    Pieces[2].bRemoved = true;
    Add(EPart::Post,0);
    Pieces.Last().Floor.AddToTranslation(FVector(400,0,0));
    const auto Chain = Failures(Pieces,Floor);
    TestTrue(TEXT("失去端柱的梁带动屋顶，邻接地基不能跨区支撑"),
        Chain.Num()==3 && Chain.Contains(3) && Chain.Contains(4) && Chain.Contains(5));
    Pieces[1].bRemoved = false;
    Pieces[2].bRemoved = false;
    Pieces[0].bRemoved = true;
    TestEqual(TEXT("拆除地基，全部上部构件脱离"), Failures(Pieces,Floor).Num(),5);

    // 三个支点仍包围重心，承载上限为 75 kN。加盖后仅重量超限。
    Pieces.Reset();
    Add(EPart::Foundation);
    Pieces[0].FoundationDepth = 200;
    Pieces[0].Contacts = (1 << 0) | (1 << 2) | (1 << 7);
    for (int32 I = 0; I < 4; ++I)
    {
        Add(EPart::Wall,I);
        Add(EPart::Post,I);
        Add(EPart::Beam,I);
    }
    TestTrue(TEXT("三点支撑足以承载未封顶建筑"), Failures(Pieces,Floor).IsEmpty());
    FPiece Roof;
    Roof.FloorId = 1;
    Roof.Id = Pieces.Num() + 1;
    Roof.Floor = Floor;
    Roof.Kind = EPart::Roof;
    const auto Overload = Failures(Pieces,Floor,&Roof);
    TestTrue(TEXT("试放屋顶使地基过载"), Overload.Contains(0) && Overload.Contains(Pieces.Num()));
    TestTrue(TEXT("拒绝试放后原结构保持稳定"), Pieces.Num() == 13 && Failures(Pieces,Floor).IsEmpty());
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHBuildingRulesTest, "GalaxyHaven.GameTools.Building",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext |
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHBuildingRulesTest::RunTest(const FString&)
{
    using namespace GH::Building;
    const FTransform Floor(FQuat(FVector::RightVector, 1.9), FVector(1500,0,95500));
    TArray<FPiece> Pieces;
    FPiece Out;
    const auto PlanPart = [&](EPart Kind, int32 Turns = 0, FVector Local = FVector(60,30,0))
    {
        Out = FPiece{};
        Out.Kind = Kind;
        Out.Floor = Floor;
        Out.FloorId = 1;
        return PlanStructure(Pieces, Local, Turns, Out);
    };
    TestTrue(TEXT("地基使用自己的稳定编号"), PlanPart(EPart::Foundation) == EPlacement::Ready &&
        Out.Id == 1 && Out.FloorId == Out.Id && Pieces.IsEmpty());
    Pieces.Add(Out);
    TestTrue(TEXT("同一位置不可重复放地基"), PlanPart(EPart::Foundation) == EPlacement::Occupied);
    TestTrue(TEXT("屋顶不可悬空"), PlanPart(EPart::Roof) == EPlacement::NeedSupport);
    const FVector Corner(-184,184,0);
    TestTrue(TEXT("角上等距选小编号墙"), PlanPart(EPart::Wall, 0, Corner) == EPlacement::Ready && Out.Slot == 1);
    Pieces.Add(Out);
    TestTrue(TEXT("同点横梁仍吸附到墙上"), PlanPart(EPart::Beam, 0, Corner) == EPlacement::Ready && Out.Slot == 1);
    Pieces.Pop();
    TestTrue(TEXT("等距角位仍可旋转"), PlanPart(EPart::Post, 2, FVector::ZeroVector) == EPlacement::Ready &&
        Out.Slot == 2);
    TestTrue(TEXT("按最近的角位吸附"), PlanPart(EPart::Post) == EPlacement::Ready &&
        Out.Id == 2 && Out.FloorId == 1 && Out.Slot == 0);
    Pieces.Add(Out);
    TestTrue(TEXT("占位冲突保留原预览位置"), PlanPart(EPart::Post) == EPlacement::Occupied &&
        Out.Slot == 0 && Pieces.Num() == 2);
    TestTrue(TEXT("单柱连通但弯矩过大"), PlanPart(EPart::Roof) == EPlacement::Overload &&
        Pieces[1].Fixed() && Pieces.Num() == 2);
    TestTrue(TEXT("旋转到对角立柱"), PlanPart(EPart::Post, 2) == EPlacement::Ready && Out.Slot == 2);
    Pieces.Add(Out);
    TestTrue(TEXT("对角立柱共同承重"), PlanPart(EPart::Roof) == EPlacement::Ready);
    Pieces.Swap(0, 2);
    TestTrue(TEXT("重排数组不改变所属地基与新编号"), PlanPart(EPart::Roof) == EPlacement::Ready &&
        Out.FloorId == 1 && Out.Id == 4);
    Pieces[2].Contacts = 0;
    TestTrue(TEXT("连接图没有锚点则拒绝"), PlanPart(EPart::Roof) == EPlacement::NeedSupport);
    Pieces[2].Contacts = 0x1ff;
    Pieces[0].bRemoved = true;
    TestTrue(TEXT("原址重建不复用已拆编号"), PlanPart(EPart::Post, 2) == EPlacement::Ready &&
        Out.Id == 4 && Out.Slot == 2 && Pieces[0].bRemoved);
    TestTrue(TEXT("没有支点的边不能借用远端立柱"), PlanPart(EPart::Beam, 2) == EPlacement::NeedSupport);
    TestTrue(TEXT("墙壁按边吸附"), PlanPart(EPart::Wall, 2) == EPlacement::Ready && Out.Slot == 2);
    Pieces.Add(Out);
    TestTrue(TEXT("墙顶可搭横梁"), PlanPart(EPart::Beam, 2) == EPlacement::Ready && Out.Slot == 2);
    Pieces.Last().Id = MAX_int32;
    TestTrue(TEXT("编号耗尽拒绝，不发生回绕"), PlanPart(EPart::Beam, 2) == EPlacement::Invalid);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHCollapseRulesTest, "GalaxyHaven.GameTools.Collapse",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext |
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHCollapseRulesTest::RunTest(const FString&)
{
    using namespace GH::Building;
    using FGroups = TArray<TArray<int32>>;
    const FTransform Floor(FQuat(FVector::RightVector, 1.9), FVector(1500,0,95500));
    const auto Part = [&](int32 Id, EPart Kind, int32 Slot = 0)
    {
        FPiece P;
        P.Id = Id;
        P.FloorId = 10;
        P.Floor = Floor;
        P.Kind = Kind;
        P.Slot = Slot;
        return P;
    };
    const TArray<FPiece> House{Part(10,EPart::Foundation), Part(20,EPart::Post),
        Part(30,EPart::Post,2), Part(40,EPart::Roof)};
    TestTrue(TEXT("空结构和不存在的地基不产生残件"), DetachedGroups({},10).IsEmpty() &&
        DetachedGroups(House,99).IsEmpty());
    TestTrue(TEXT("对角双柱屋顶稳定"), DetachedGroups(House,10).IsEmpty());

    auto Pieces = House;
    Pieces[0].Contacts = 0;
    Pieces[2].Id = Pieces[1].Id;
    TestTrue(TEXT("重复构件编号不能产生部分脱落结果"), DetachedGroups(Pieces,10).IsEmpty());
    Pieces = House;
    Pieces[1].bRemoved = true;
    TestTrue(TEXT("主动拆柱不计入残件，单支点弯矩使屋顶失稳"),
        DetachedGroups(Pieces,10) == FGroups{{40}});
    TestTrue(TEXT("试算保留原来的静态和拆除状态"), Pieces[1].bRemoved && Pieces[2].Fixed() &&
        Pieces[3].Fixed() && Pieces[3].BrokenSupports.IsEmpty());
    Pieces[3].GroupId = 81;
    TestTrue(TEXT("移交后不重复释放"), DetachedGroups(Pieces,10).IsEmpty());
    Pieces.Add(Part(50,EPart::Post));
    Pieces.Add(Part(60,EPart::Roof));
    TestTrue(TEXT("新编号原址重建不继承旧接头"), DetachedGroups(Pieces,10).IsEmpty());

    Pieces = House;
    auto& Neighbor = Pieces.Add_GetRef(Part(100,EPart::Foundation));
    Neighbor.FloorId = 100;
    Neighbor.Floor.AddToTranslation(Neighbor.Floor.TransformVector(FVector(400,0,0)));
    Pieces[0].Contacts = 0x7;
    TestTrue(TEXT("仅一侧接地时整组失稳并保留内部接头，邻接地基独立"),
        DetachedGroups(Pieces,10) == FGroups{{10,20,30,40}} && DetachedGroups(Pieces,100).IsEmpty());
    Pieces[0].Contacts = 0;
    TestTrue(TEXT("彻底失去地面锚点也只释放一组"), DetachedGroups(Pieces,10) == FGroups{{10,20,30,40}});
    Pieces[0].bRemoved = true;
    const uint64 Joint = JointId(Pieces[3], Pieces[1]);
    const uint64 Cuts[] = {Joint, Joint};
    const FGroups Split{{20},{30,40}};
    TestTrue(TEXT("拆地基再断一个屋顶接头，重复断边不改变分组"),
        DetachedGroups(Pieces,10,Cuts) == Split && Pieces[3].BrokenSupports.IsEmpty());
    Pieces.Swap(1,3);
    TestTrue(TEXT("打乱输入仍按稳定编号排序"), DetachedGroups(Pieces,10,Cuts) == Split);

    Pieces = House;
    TestTrue(TEXT("有地基时断单个屋顶接头，余下单柱承受不了弯矩"),
        DetachedGroups(Pieces,10,Cuts) == FGroups{{40}});
    Pieces[3].BrokenSupports.Add(20);
    TestTrue(TEXT("已提交断边参与后续静载复核"), !Pieces[1].Supports(Pieces[3]) &&
        Pieces[2].Supports(Pieces[3]) && Failures(Pieces,Floor) == TArray<int32>{3} &&
        DetachedGroups(Pieces,10) == FGroups{{40}});
    auto Rebuilt = Pieces;
    Rebuilt[1].Id = 51;
    TestTrue(TEXT("更换原位立柱后旧断边不能破坏新接头"), Rebuilt[1].Supports(Rebuilt[3]) &&
        DetachedGroups(Rebuilt,10,Cuts).IsEmpty());
    Pieces.Add(Part(50,EPart::Post,1));
    TestTrue(TEXT("保留两个完好支点时断接头不强制脱落"), DetachedGroups(Pieces,10).IsEmpty());
    Pieces[3].BrokenSupports.Reset();
    Pieces[1].BrokenSupports.Add(10);
    TestTrue(TEXT("柱脚断开不能靠屋顶反向悬挂，双支点屋顶仍保留"),
        DetachedGroups(Pieces,10) == FGroups{{20}});
    Pieces.Pop();
    TestTrue(TEXT("柱脚断开后重新分力，屋顶跟随断柱一起脱落"),
        DetachedGroups(Pieces,10) == FGroups{{20,40}});

    // 两道梁与屋顶通过单柱传力，柱承担 18.62 kN，超过 16 kN 的限值。
    Pieces = {Part(10,EPart::Foundation), Part(20,EPart::Post), Part(30,EPart::Beam),
        Part(40,EPart::Beam,1), Part(50,EPart::Roof)};
    TestTrue(TEXT("柱过载后柱底断开，上部梁柱屋顶保持连通"),
        DetachedGroups(Pieces,10) == FGroups{{20,30,40,50}});
    Pieces[0].Contacts = 0x7;
    TestTrue(TEXT("地基同时失稳也不会重新接上已折断的柱底"),
        DetachedGroups(Pieces,10) == FGroups{{10},{20,30,40,50}});
    Pieces[0].Contacts = 0;
    TestTrue(TEXT("先排除无锚点的完整组，避免在掉落后继续静载断边"),
        DetachedGroups(Pieces,10) == FGroups{{10,20,30,40,50}});
    return true;
}
#endif
