#include "Building/GHBuildingReplica.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include <limits>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHBuildingReplicaTest, "GalaxyHaven.GameTools.BuildingReplica",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext |
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHBuildingReplicaTest::RunTest(const FString&)
{
    using namespace GH::Building;
    const auto Make = [](int32 Id, int32 Version, EPart Kind, uint8 Slot = 0)
    {
        FGHPlacedPart Part;
        Part.Id = Id;
        Part.FloorId = Kind == EPart::Foundation ? Id : 10;
        Part.Kind = uint8(Kind);
        Part.Slot = Slot;
        Part.Revision = Version;
        Part.Floor = FTransform::Identity;
        Part.FoundationDepth = 40;
        Part.Contacts = 0x1ff;
        return Part;
    };
    TArray<FGHPlacedPart> Current;
    int32 Revision = INDEX_NONE;
    // 每次拒绝都核对原版本和全部记录，包含已删除项与接头数组。
    const auto Reject = [&](const TCHAR* Label, int32 Base, int32 Version, TConstArrayView<FGHPlacedPart> Batch,
        EApply Expected = EApply::NeedSnapshot)
    {
        const auto Before = Current;
        const int32 Previous = Revision;
        const auto Result = ApplyRecords(Current, Revision, Base, Version, Batch);
        bool bSame = Previous == Revision && Before.Num() == Current.Num();
        for (int32 I = 0; bSame && I < Before.Num(); ++I)
            bSame = FGHPlacedPart::StaticStruct()->CompareScriptStruct(&Before[I], &Current[I], 0);
        TestTrue(Label, Result == Expected && bSame);
    };

    const auto Floor = Make(10,1,EPart::Foundation);
    Reject(TEXT("未同步时不能直接接增量"), 0,1,{Floor});
    Reject(TEXT("零版快照不能带未来记录"), INDEX_NONE,0,{Floor});
    TestTrue(TEXT("空服初始快照"), ApplyRecords(Current,Revision,INDEX_NONE,0,{}) == EApply::Applied &&
        Revision == 0 && Current.IsEmpty());
    TestTrue(TEXT("首件从版本零开始"), ApplyRecords(Current,Revision,0,1,{Floor}) == EApply::Applied &&
        Revision == 1 && Current.Num() == 1);
    {
        auto A = Make(20,2,EPart::Module);
        A.Spec.Shape = EGHShape::Rod1;
        A.Spec.Material = 1;
        A.HostId = 10;
        A.LocalCm = FIntVector(-30,0,50);
        auto B = A;
        B.Id = 30;
        B.LocalCm.X = 30;
        auto Bar = A;
        Bar.Id = 40;
        Bar.Spec.Shape = EGHShape::Bar1;
        Bar.HostId = A.Id;
        Bar.LinkId = B.Id;
        Bar.LocalCm = FIntVector(0,0,110);
        auto Lost = A;
        Lost.Revision = 3;
        Lost.GroupId = A.Id;
        auto Fake = Bar;
        Fake.LinkId = 0;
        Reject(TEXT("单端模块不能失去主支座"),INDEX_NONE,3,{Floor,Lost,B,Fake});
        Fake.LinkId = 25;
        Reject(TEXT("副支座必须真实存在"),INDEX_NONE,3,{Floor,Lost,B,Fake});
        Fake = Bar;
        Fake.BrokenSupports.Add(B.Id);
        Reject(TEXT("副接头已断不能恢复静态"),INDEX_NONE,3,{Floor,Lost,B,Fake});
        Fake = Bar;
        Fake.Drill.Remaining = .5f;
        Fake.Drill.Boxes.Emplace(FVector(-50,-10,-10),FVector(0,10,10));
        Reject(TEXT("已钻去副接点不能按原尺寸传力"),INDEX_NONE,3,{Floor,Lost,B,Fake});
        Fake = B;
        Fake.LocalCm.X = 60;
        Reject(TEXT("副支座只共边不算接触"),INDEX_NONE,3,{Floor,Lost,Fake,Bar});
        Fake = B;
        Fake.GroupId = B.Id;
        Reject(TEXT("已脱落的副支座不能传力"),INDEX_NONE,3,{Floor,Lost,Fake,Bar});
        Fake.GroupId = 0;
        Fake.bRemoved = true;
        Reject(TEXT("已拆除的副支座不能传力"),INDEX_NONE,3,{Floor,Lost,Fake,Bar});
        TestTrue(TEXT("主支座脱落增量保留双接点模块"),
            ApplyRecords(Current,Revision,INDEX_NONE,2,{Floor,A,B,Bar}) == EApply::Applied &&
            ApplyRecords(Current,Revision,2,3,{Lost}) == EApply::Applied &&
            Current.Last().HostId == A.Id && Current.Last().LinkId == B.Id && !Current.Last().GroupId);
        Lost.Revision = 4;
        Lost.GroupId = 0;
        Lost.bRemoved = true;
        TestTrue(TEXT("清场后乱序快照也可用完整副接点恢复"),
            ApplyRecords(Current,Revision,INDEX_NONE,4,{Bar,Lost,Floor,B}) == EApply::Applied &&
            Current[1].bRemoved && Current.Last().Id == Bar.Id && !Current.Last().bRemoved);
        Current = {Floor};
        Revision = 1;
    }
    {
        auto A = Make(1,1,EPart::Module);
        A.FloorId = A.Id;
        A.Spec.Material = 1;
        A.Spec.Shape = EGHShape::Tile1;
        A.LocalCm.Z = 10;
        auto B = A;
        B.FloorId = B.Id = 2;
        B.Floor.SetLocation(FVector(100.,0.,0.));
        auto Bridge = A;
        Bridge.Id = 3;
        Bridge.HostId = A.Id;
        Bridge.LinkId = B.Id;
        Bridge.LocalCm = FIntVector(50,0,30);
        auto Child = Bridge;
        Child.Id = 4;
        Child.HostId = Bridge.Id;
        Child.LinkId = 0;
        Child.LocalCm.Z += 20;
        TArray<FGHPlacedPart> Live;
        int32 Serial = INDEX_NONE;
        TestTrue(TEXT("带子件的跨根组合"),ApplyRecords(Live,Serial,INDEX_NONE,1,{Child,A,Bridge,B}) == EApply::Applied);
        A.bRemoved = true;
        A.Revision = 2;
        TestTrue(TEXT("首个落地件被拆，允许剩余承载链和完整快照"),
            ApplyRecords(Live,Serial,1,2,{A}) == EApply::Applied &&
            ApplyRecords(Live,Serial,INDEX_NONE,3,{Child,Bridge,B,A}) == EApply::Applied);
        B.bRemoved = true;
        B.Revision = 4;
        TestTrue(TEXT("失去两端不能保留静态件"),
            ApplyRecords(Live,Serial,3,4,{B}) == EApply::NeedSnapshot && Serial == 3 && !Live[1].bRemoved);
    }
    const auto Post = Make(20,2,EPart::Post);
    // 一对柱与地基的两条边在初始快照、增量、补发快照和脱落中保持独立。
    {
        auto Half = Post;
        Half.JointDamageA = 50;
        Half.Revision = 3;
        TestTrue(TEXT("晚加入收到柱脚损伤"), ApplyRecords(Current,Revision,INDEX_NONE,3,{Half,Floor}) ==
            EApply::Applied && Current[1].JointDamageA == 50 && !Current[1].JointDamageB);
        auto Cut = Half;
        Cut.JointDamageA = JointHealth;
        Reject(TEXT("同一记录版本不能偷改损伤"), INDEX_NONE,4,{Floor,Cut});
        Cut.Revision = 4;
        TestTrue(TEXT("单边断开不转组"), ApplyRecords(Current,Revision,3,4,{Cut}) == EApply::Applied &&
            Current[1].JointDamageA == JointHealth && !Current[1].JointDamageB && !Current[1].GroupId);
        Half.Revision = 5;
        Reject(TEXT("后续快照不能复活旧接头"), INDEX_NONE,5,{Floor,Half});
        Reject(TEXT("后续增量不能复活旧接头"), 4,5,{Half});
        auto Wrong = Floor;
        Wrong.Revision = 5;
        Wrong.JointDamageA = 50;
        Reject(TEXT("地基不能携带柱脚损伤"), 4,5,{Wrong});
        Cut.Revision = 5;
        Cut.JointDamageB = JointHealth + 1;
        Reject(TEXT("损伤越界"), 4,5,{Cut});
        Cut.JointDamageB = JointHealth;
        Reject(TEXT("断光的柱不能保持静态"), 4,5,{Cut});
        Cut.GroupId = Cut.Id;
        TestTrue(TEXT("双边断开和转组整批提交"), ApplyRecords(Current,Revision,4,5,{Cut}) == EApply::Applied &&
            Current[1].JointDamageA == JointHealth && Current[1].JointDamageB == JointHealth &&
            Current[1].GroupId == Cut.Id);
        Current = {Floor};
        Revision = 1;
    }
    {
        auto Stone = Make(20,2,EPart::Wall);
        Stone.bStone = true;
        Reject(TEXT("加固墙缺少方案编号"), INDEX_NONE,2,{Floor,Stone});
        Stone.WallDefinitionId = 9001;
        TestTrue(TEXT("石墙随完整快照恢复"), ApplyRecords(Current,Revision,INDEX_NONE,2,{Floor,Stone}) ==
            EApply::Applied && Current.Last().bStone);
        Stone.Revision = 3;
        Stone.WallDefinitionId = 9002;
        Reject(TEXT("同一墙号不可更换方案"), 2,3,{Stone});
        Stone.WallDefinitionId = 0;
        Stone.bStone = false;
        Reject(TEXT("禁止沿用石墙编号降级"), 2,3,{Stone});
        Stone.bDoorFrame = true;
        Reject(TEXT("门框缺少开口格表"), INDEX_NONE,3,{Floor,Stone});
        auto Invalid = Make(30,3,EPart::Post);
        Invalid.bStone = true;
        Reject(TEXT("立柱不能冒充石墙"), 2,3,{Invalid});
        Current = {Floor};
        Revision = 1;
    }
    const auto Other = Make(30,3,EPart::Post,2);
    const auto Roof = Make(40,4,EPart::Roof);
    Reject(TEXT("缺少前一版本请求快照"), 2,3,{Other});
    Reject(TEXT("增量不能跳号"), 1,3,{Other});
    Reject(TEXT("空增量不能推进版本"), 1,2,{});
    Reject(TEXT("同批重复写入整批拒绝"), 1,2,{Post,Post});
    Reject(TEXT("快照重复编号整批拒绝"), INDEX_NONE,4,{Post,Floor,Post});
    TestTrue(TEXT("乱序快照跨版本补齐，按编号排序"),
        ApplyRecords(Current,Revision,INDEX_NONE,4,{Roof,Other,Floor,Post}) == EApply::Applied &&
        Revision == 4 && Current.Num() == 4 && Current[0].Id == 10 && Current[1].Id == 20 &&
        Current[2].Id == 30 && Current[3].Id == 40);
    Reject(TEXT("忽略旧增量"), 1,2,{Post}, EApply::Ignored);
    Reject(TEXT("忽略同版快照"), INDEX_NONE,4,{Floor}, EApply::Ignored);

    auto Removed = Post;
    Removed.bRemoved = true;
    Removed.Revision = 5;
    auto Fallen = Roof;
    Fallen.Revision = 5;
    Fallen.GroupId = 40;
    Fallen.BrokenSupports.Add(20);
    Reject(TEXT("增量记录必须属于当前批次"), 4,5,{Removed,Roof});
    TestTrue(TEXT("拆柱并移交屋顶，保留历史引用与未涉及件"),
        ApplyRecords(Current,Revision,4,5,{Fallen,Removed}) == EApply::Applied &&
        Current.Num() == 4 && Current[1].bRemoved && Current[2].Revision == 3 &&
        Current[3].GroupId == 40 && Current[3].BrokenSupports.Contains(20));
    Reject(TEXT("重发不会产生第二组"), 4,5,{Fallen,Removed}, EApply::Ignored);
    Reject(TEXT("不能复活已删除编号"), 5,6,{Make(20,6,EPart::Post)});
    Reject(TEXT("已脱落的屋顶不能直接回到静态槽"), 5,6,{Make(40,6,EPart::Roof)});
    auto Cleared = Fallen;
    Cleared.Revision = 6;
    Cleared.GroupId = 0;
    Cleared.bRemoved = true;
    const auto Replacement = Make(50,6,EPart::Post);
    TestTrue(TEXT("整组清理和原位重建使用独立编号"),
        ApplyRecords(Current,Revision,5,6,{Replacement,Cleared}) == EApply::Applied &&
        Current.Num() == 5 && Current[1].bRemoved && Current[3].bRemoved &&
        !Current[3].GroupId && Current[4].Id == 50);

    const auto Wall = Make(60,7,EPart::Wall);
    const auto Invalid = [&](const TCHAR* Label, auto Change)
    {
        auto Bad = Wall;
        Change(Bad);
        Reject(Label, 6,7,{Bad});
    };
    Invalid(TEXT("构件编号非法"), [](auto& P) { P.Id = 0; });
    Invalid(TEXT("构件类型非法"), [](auto& P) { P.Kind = 255; });
    Invalid(TEXT("边号越界"), [](auto& P) { P.Slot = 4; });
    Invalid(TEXT("无效地基引用"), [](auto& P) { P.FloorId = 30; });
    Invalid(TEXT("无效残件组引用"), [](auto& P) { P.GroupId = 30; });
    Invalid(TEXT("组号必须是最小成员"), [](auto& P) { P.GroupId = 61; });
    Invalid(TEXT("删除件不得同时在残件组"), [](auto& P) { P.bRemoved = true; P.GroupId = 60; });
    Invalid(TEXT("九个接触点以外的位无效"), [](auto& P) { P.Contacts = 0x200; });
    Invalid(TEXT("深度必须有限"), [](auto& P) { P.FoundationDepth = std::numeric_limits<double>::infinity(); });
    Invalid(TEXT("接头不能引用自己"), [](auto& P) { P.BrokenSupports.Add(60); });
    Invalid(TEXT("缺失接头另一端"), [](auto& P) { P.BrokenSupports.Add(99); });
    Invalid(TEXT("同一断边不可重复"), [](auto& P) { P.BrokenSupports = {10,10}; });
    Reject(TEXT("有效记录后遇到已占槽位仍不提交"), 6,7,{Wall,Make(70,7,EPart::Post)});
    Reject(TEXT("不能把已有柱移到空闲槽"), 6,7,{Make(50,7,EPart::Post,1)});
    Reject(TEXT("不能把已有柱替换为梁"), 6,7,{Make(50,7,EPart::Beam)});
    auto Moved = Make(50,7,EPart::Post);
    Moved.FloorId = 70;
    Reject(TEXT("不能把已有柱改挂到另一块合法地基"), 6,7,{Make(70,7,EPart::Foundation),Moved});
    auto Shifted = Make(10,7,EPart::Foundation);
    Shifted.Floor.AddToTranslation(FVector(10,0,0));
    Reject(TEXT("不能移动已有地基"), 6,7,{Shifted});
    auto Deeper = Make(10,7,EPart::Foundation);
    ++Deeper.FoundationDepth;
    Reject(TEXT("不能改写已有地基深度"), 6,7,{Deeper});
    TestTrue(TEXT("异常消息后仍可接受原始更新"), ApplyRecords(Current,Revision,6,7,{Wall}) == EApply::Applied);

    auto Base = Floor;
    Base.bRemoved = true;
    Base.Revision = 8;
    Reject(TEXT("删除地基不得遗留悬空的静态件"), 7,8,{Base});
    auto Group = Other;
    Group.Revision = Group.GroupId = 30;
    auto Member = Replacement;
    Member.Revision = Member.GroupId = 30;
    auto Panel = Wall;
    Panel.Revision = Panel.GroupId = 30;
    Fallen.Revision = Fallen.GroupId = 30;
    Fallen.BrokenSupports.Reset();
    Reject(TEXT("快照不能复活清理过的屋顶"), INDEX_NONE,30,{Fallen,Member,Panel,Group,Base,Removed});
    Reject(TEXT("快照不能丢失已清理编号的历史"), INDEX_NONE,30,{Member,Panel,Group,Base,Removed});
    auto Stale = Cleared;
    --Stale.Revision;
    Reject(TEXT("快照不能回退单条记录的版本"), INDEX_NONE,30,{Member,Panel,Group,Base,Removed,Stale});
    auto Rewritten = Cleared;
    Rewritten.BrokenSupports.Reset();
    Reject(TEXT("快照不能在同一记录版本改写断边"), INDEX_NONE,30,{Member,Panel,Group,Base,Removed,Rewritten});
    auto Relocated = Panel;
    Relocated.Slot = 1;
    Reject(TEXT("快照不能把墙移到空闲槽"), INDEX_NONE,30,{Member,Relocated,Group,Base,Removed,Cleared});
    TestTrue(TEXT("拒绝后仍可整批恢复，允许先收到成员再收到组首"),
        ApplyRecords(Current,Revision,INDEX_NONE,30,{Member,Panel,Group,Base,Removed,Cleared}) == EApply::Applied &&
        Revision == 30 && Current.Num() == 6 && Current[0].bRemoved && Current[1].bRemoved &&
        Current[2].GroupId == 30 && Current[3].bRemoved && Current[4].GroupId == 30 && Current[5].GroupId == 30);
    Reject(TEXT("旧快照不能覆盖新状态"), INDEX_NONE,7,{Floor}, EApply::Ignored);
    TArray<FGHPlacedPart> Fresh;
    int32 NewRevision = INDEX_NONE;
    TestTrue(TEXT("新场景使用独立记录和游标，可再次从原编号开始"),
        ApplyRecords(Fresh,NewRevision,INDEX_NONE,4,{Floor,Roof}) == EApply::Applied &&
        NewRevision == 4 && Fresh.Num() == 2 && !Fresh[1].bRemoved);
    // 跨页时上层件可能先于实际承载板出现。重建后只接受相同姿态的后续增量。
    auto Plate = Make(30,3,EPart::StairDeck);
    Plate.Rotation = 6;
    auto Stair = Make(31,4,EPart::Stairs);
    Stair.HostId = Plate.Id;
    Stair.Rotation = 6;
    auto Upper = Make(32,5,EPart::Post);
    Upper.Level = 1;
    Upper.HostId = Plate.Id;
    Upper.Rotation = 12;
    Fresh.Reset();
    NewRevision = INDEX_NONE;
    TestTrue(TEXT("不同楼层可共用角号"), ApplyRecords(Fresh, NewRevision, INDEX_NONE, 5,
        {Upper,Stair,Plate,Post,Floor}) == EApply::Applied && Fresh.Num() == 5);
    const auto RejectPose = [&](const FGHPlacedPart& Bad)
    {
        return ApplyRecords(Fresh, NewRevision, 5, 6, {Bad}) == EApply::NeedSnapshot &&
            Fresh.Num() == 5 && NewRevision == 5 && Fresh.Last().Rotation == 12;
    };
    Upper.Revision = 6;
    Upper.Rotation = 6;
    TestTrue(TEXT("同编号不可偷换合法姿态"), RejectPose(Upper));
    TestTrue(TEXT("屋顶与楼梯口互斥"), RejectPose(Make(33,6,EPart::Roof)));
    auto Fake = Make(33,6,EPart::Post,7);
    Fake.Level = 1;
    Fake.HostId = Post.Id;
    TestTrue(TEXT("不能把立柱当楼板"), RejectPose(Fake));
    Fake.HostId = Plate.Id;
    Fake.Rotation = 1;
    TestTrue(TEXT("拒绝未对齐的柱脚"), RejectPose(Fake));
    auto Ornament = Make(33,6,EPart::Decor);
    Ornament.Offset = FIntPoint(175, 0);
    Ornament.Rotation = 3;
    TestTrue(TEXT("摆件不能转出板面"), RejectPose(Ornament));
    Ornament.Offset = FIntPoint::ZeroValue;
    Ornament.Level = 1;
    Ornament.HostId = Plate.Id;
    TestTrue(TEXT("快照不能让摆件悬在楼梯口"), RejectPose(Ornament));
    auto WrongStair = Make(33,6,EPart::Stairs);
    WrongStair.HostId = Plate.Id;
    TestTrue(TEXT("楼梯方向和开口不符"), RejectPose(WrongStair));
    FGHBuildTuning Settings;
    Settings.SnapExitCm = -1;
    Settings.ContactSkinCm = std::numeric_limits<double>::quiet_NaN();
    Settings.MaxLiftSteps = 999;
    Settings.Normalize();
    TestTrue(TEXT("配置边界和非有限值归一化"), Settings.SnapExitCm >= Settings.SnapEnterCm &&
        Settings.ContactSkinCm == FGHBuildTuning{}.ContactSkinCm && Settings.MaxLiftSteps < 255);
    return true;
}
#endif
