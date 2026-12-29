#include "Building/GHBuildingReplica.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Building/GHBuildingSync.h"
#include "Misc/AutomationTest.h"
#include <limits>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHBuildingReplicaTest, "GalaxyHaven.GameTools.BuildingReplica",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext |
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHBuildingReplicaTest::RunTest(const FString&)
{
    using namespace GH::Building;
    const auto Make = [](int32 Id, int32 Version, int32 Host = 0, int32 Z = 10)
    {
        FGHPlacedPart Part;
        Part.Id = Id;
        Part.FloorId = Host ? 10 : Id;
        Part.HostId = Host;
        Part.Kind = EPart::Module;
        Part.Spec.Shape = EGHShape::Cube;
        Part.Spec.Material = 1;
        Part.Revision = Version;
        Part.LocalCm.Z = Z;
        Part.Floor = FTransform::Identity;
        Part.Contacts = Host ? 0 : 1;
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
            bSame = SameRecord(Before[I],Current[I],0.);
        TestTrue(Label, Result == Expected && bSame);
    };

    const auto Floor = Make(10,1);
    {
        TArray<FGHPlacedPart> Stack;
        int32 Version = INDEX_NONE;
        auto Right = Make(20,1);
        Right.HostId = Floor.Id;
        Right.ModuleDamage = 2;
        Right.Floor.SetLocation(FVector(20,0,0));
        if (!TestTrue(TEXT("独立地脚与侧向接头同步"),
            ApplyRecords(Stack,Version,INDEX_NONE,1,{Floor,Right}) == EApply::Applied)) return false;
        auto CatchUp = Stack;
        int32 SnapshotRevision = Version;
        auto Raised = Make(20,2,10,30);
        TestTrue(TEXT("改变接地身份不得同时清除损伤"),
            ApplyRecords(Stack,Version,1,2,{Raised}) == EApply::NeedSnapshot && Version == 1 &&
            Stack[1].ModuleDamage == 2 && Stack[1].FloorId == 20);
        Raised.ModuleDamage = 2;
        if (!TestTrue(TEXT("复用原编号从地面移至相邻件上方"),
            ApplyRecords(Stack,Version,1,2,{Raised}) == EApply::Applied && Stack[1].FloorId == 10 &&
            Stack[1].ModuleDamage == 2 && !Stack[1].Contacts)) return false;
        Right.Revision = 3;
        Right.Floor = FTransform::Identity;
        Right.LocalCm.X = 20;
        TestTrue(TEXT("回到地面恢复独立锚点，身份和结算伤损不变"),
            ApplyRecords(Stack,Version,2,3,{Right}) == EApply::Applied && Stack[1].FloorId == 20 &&
            Stack[1].ModuleDamage == 2 && Stack[1].Contacts);
        TestTrue(TEXT("漏收抬起的一版，完整快照仍能补齐重新着地后的坐标基准"),
            ApplyRecords(CatchUp,SnapshotRevision,INDEX_NONE,3,{Floor,Right}) == EApply::Applied &&
            CatchUp[1].Floor.Equals(Right.Floor) && CatchUp[1].LocalCm == Right.LocalCm);
        auto Bad = Floor;
        Bad.Revision = 4;
        Bad.HostId = Right.Id;
        Bad.FloorId = Right.Id;
        Bad.Contacts = 0;
        Bad.LocalCm = FIntVector(20,0,30);
        Bad.ModuleDamage = 1;
        auto Base = Right;
        Base.Revision = 4;
        Base.HostId = 0;
        TestTrue(TEXT("旧件版本落后也不能在单次移动中更改损伤"),
            ApplyRecords(Stack,Version,3,4,{Bad,Base}) == EApply::NeedSnapshot &&
            Version == 3 && Stack[0].ModuleDamage == 0 && Stack[0].FloorId == Floor.Id);
    }
    Reject(TEXT("未同步时不能直接接增量"), 0,1,{Floor});
    Reject(TEXT("零版快照不能带未来记录"), INDEX_NONE,0,{Floor});
    TestTrue(TEXT("空服初始快照"), ApplyRecords(Current,Revision,INDEX_NONE,0,{}) == EApply::Applied &&
        Revision == 0 && Current.IsEmpty());
    TestTrue(TEXT("首件从版本零开始"), ApplyRecords(Current,Revision,0,1,{Floor}) == EApply::Applied &&
        Revision == 1 && Current.Num() == 1);
    {
        auto Base = Make(11,2);
        Base.FloorId = Base.Id;
        Base.Spec.Shape = EGHShape::Rod4;
        Base.Spec.Material = 1;
        Base.LocalCm.Z = 200;
        Base.Contacts = 1;
        TArray<FGHPlacedPart> Copy;
        int32 Version = INDEX_NONE;
        if (!TestTrue(TEXT("复制接地方材"),ApplyRecords(Copy,Version,INDEX_NONE,2,{Base})==EApply::Applied)) return false;
        auto Cut = Base;
        Cut.Revision = 3;
        Cut.Spec.EndCm = 260.;
        Cut.LocalCm.Z = 130;
        TestTrue(TEXT("截短保留编号"),ApplyRecords(Copy,Version,2,3,{Cut})==EApply::Applied &&
            Copy.Num()==1 && Copy[0].Id==Base.Id && Copy[0].Spec.EndCm==260.);
        Base.Revision = 4;
        TestTrue(TEXT("拒绝原地加长"),ApplyRecords(Copy,Version,3,4,{Base})==EApply::NeedSnapshot &&
            Version==3 && Copy[0].Spec.EndCm==260.);
    }
    {
        auto Large = Make(7,2);
        Large.HostId = 10;
        Large.LinkId = 11;
        for (int32 I = 0; I < PageWords+1; ++I) Large.ExtraSupports.Add(I+12);
        Large.Drill.Remaining = .5f;
        Large.Drill.Materialize().Emplace(FVector(-10,-10,-10),FVector(0,10,10));
        TArray<FGHPlacedPart> Outgoing{Large};
        FInbox Inbox;
        FGHBuildingPage Page;
        int32 Offset = 0, Word = 0;
        FillBuildingPage(Page,Outgoing,1,Offset,Word);
        if (!TestTrue(TEXT("多接面首片只暂存"),Inbox.Append(Page) == EPage::More && !Offset && Word > 0)) return false;
        const auto Last = [&](const FGHPlacedPart& Record)
        {
            FGHBuildingPage Tail;
            TArray<FGHPlacedPart> Copy{Record};
            int32 Index = Offset, Start = Word;
            FillBuildingPage(Tail,Copy,1,Index,Start);
            return Inbox.Append(Tail);
        };
        auto Mixed = Large;
        Mixed.Floor.AddToTranslation(FVector(1,0,0));
        TestTrue(TEXT("另一姿态的尾片即使单页校验正确也不能合并"),Last(Mixed) == EPage::Invalid);
        Mixed = Large;
        Mixed.Drill.Materialize()[0].Max.X = 1.;
        TestTrue(TEXT("另一钻孔余料的尾片不能合并，拒绝后原尾片仍可用"),
            Last(Mixed) == EPage::Invalid && Inbox.Records.IsEmpty() &&
            Last(Large) == EPage::Complete && Inbox.Records[0].ExtraSupports == Large.ExtraSupports);
    }
    {
        // 仅测试分页、损坏和重组。完整接点图在合并后统一校验。
        auto Large = Make(7,2);
        for (int32 I = 0; I < 610; ++I) Large.ExtraSupports.Add(10+I);
        Large.BrokenSupports = {10,11};
        for (int32 I = 0; I < FGHBrokenFace::MaxFaces; ++I)
        {
            auto& Cut = Large.BrokenFaces.AddDefaulted_GetRef();
            Cut.LowerId = 10+I;
            Cut.Direction = 3;
            Cut.Min = FVector(20*I,0,0);
            Cut.Max = FVector(20*I+20,20,0);
        }
        auto Source = Large;
        Source.ModuleDamage = 12;
        Source.AssemblyPath = {4,7};
        Source.GroupId = 7;
        Source.Contacts = 0;
        Source.Drill.Remaining = .5f;
        Source.Drill.Materialize().Emplace(FVector(-10,-10,-10),FVector(0,10,10));
        FPiece Piece{Source};
        Piece.GuideAxis = 2;
        Piece.Motion = MakeShared<FMotion>();
        ++Source.Revision;
        const FGHPlacedPart Published{Piece,Source.Revision};
        Piece.Drill.Materialize().Reset();
        TestTrue(TEXT("构件往返保留损伤、钻孔、断面与分组，发布使用新版本"),
            SameRecord(Source,Published,0.));
        const FPiece Restored{Published};
        TestTrue(TEXT("还原构件不携带场景运动、碰撞体或预览轴"),
            !Restored.Motion && !Restored.Body.IsValid() && Restored.GuideAxis == INDEX_NONE);
        TArray<FGHPlacedPart> Outgoing{Large};
        FGHBuildingPage First;
        FInbox Inbox;
        int32 Offset = 0, Word = 0;
        FillBuildingPage(First,Outgoing,1,Offset,Word);
        if (!TestTrue(TEXT("断面跨页按完整矩形分割且保留发送原件"),!Offset && Word > 0 &&
            !First.Records[0].BrokenFaces.IsEmpty() && First.Records[0].BrokenFaces.Num() < Large.BrokenFaces.Num() &&
            Outgoing[0].BrokenFaces == Large.BrokenFaces)) return false;
        auto Bad = First;
        Bad.Records[0].BrokenFaces[0].Min.X += 1.;
        if (!TestTrue(TEXT("断面单页损坏不能污染接收缓冲"),
            Inbox.Append(Bad) == EPage::Invalid && Inbox.Faces.IsEmpty() && Inbox.Records.IsEmpty() &&
            Inbox.Append(First) == EPage::More && Inbox.Faces == First.Records[0].BrokenFaces)) return false;
        auto OtherPayload = Outgoing;
        OtherPayload[0].BrokenFaces.Last().Max.Y += 1.;
        FGHBuildingPage Mixed, Tail;
        int32 OtherOffset = Offset, OtherWord = Word;
        FillBuildingPage(Mixed,OtherPayload,1,OtherOffset,OtherWord);
        FillBuildingPage(Tail,Outgoing,1,Offset,Word);
        TestTrue(TEXT("不同断口的合法尾页不能混拼，原尾页可重试"),
            Inbox.Append(Mixed) == EPage::Invalid && Inbox.Records.IsEmpty() &&
            Inbox.Faces == First.Records[0].BrokenFaces && Inbox.Append(Tail) == EPage::Complete &&
            Inbox.Records[0].BrokenFaces == Large.BrokenFaces &&
            Inbox.Records[0].ExtraSupports == Large.ExtraSupports &&
            Inbox.Records[0].BrokenSupports == Large.BrokenSupports && Offset == 1 && !Word);
    }
    const auto Middle = Make(20,2,10,30);
    auto Other = Make(30,3);
    Other.LocalCm.X = 200;
    const auto Top = Make(40,4,20,50);
    Reject(TEXT("缺少前一版本请求快照"),2,3,{Other});
    Reject(TEXT("增量不能跳号"),1,3,{Other});
    Reject(TEXT("空增量不能推进版本"),1,2,{});
    Reject(TEXT("同批重复写入整批拒绝"),1,2,{Middle,Middle});
    Reject(TEXT("快照重复编号整批拒绝"),INDEX_NONE,4,{Middle,Floor,Middle});
    if (!TestTrue(TEXT("乱序快照跨版本补齐，按编号排序"),
        ApplyRecords(Current,Revision,INDEX_NONE,4,{Top,Other,Floor,Middle}) == EApply::Applied &&
        Revision == 4 && Current.Num() == 4 && Current[0].Id == 10 && Current[1].Id == 20 &&
        Current[2].Id == 30 && Current[3].Id == 40)) return false;
    Reject(TEXT("忽略旧增量"),1,2,{Middle},EApply::Ignored);
    Reject(TEXT("忽略同版快照"),INDEX_NONE,4,{Floor},EApply::Ignored);
    auto Forged = Top;
    Forged.ModuleDamage = 50;
    Reject(TEXT("同一版本不能偷改损伤"),INDEX_NONE,5,{Floor,Other,Middle,Forged});
    Forged = Top;
    Forged.AssemblyPath = {10,1,2};
    Reject(TEXT("同一版本不能重组"),INDEX_NONE,5,{Floor,Other,Middle,Forged});
    auto Removed = Middle;
    Removed.bRemoved = true;
    Removed.Revision = 5;
    auto Fallen = Top;
    Fallen.Revision = 5;
    Fallen.GroupId = 40;
    Fallen.BrokenSupports.Add(20);
    Reject(TEXT("增量记录必须属于当前批次"),4,5,{Removed,Top});
    Reject(TEXT("拆掉支撑不得遗留悬空静态件"),4,5,{Removed});
    if (!TestTrue(TEXT("拆掉中段并移交顶端，保留历史引用与未涉及件"),
        ApplyRecords(Current,Revision,4,5,{Removed,Fallen}) == EApply::Applied &&
        Current[1].bRemoved && Current[2].Revision == 3 && Current[3].BrokenSupports.Contains(20))) return false;
    auto Cleared = Fallen;
    Cleared.Revision = 6;
    Cleared.GroupId = 0;
    Cleared.bRemoved = true;
    auto Revived = Middle;
    Revived.Revision = 6;
    Reject(TEXT("原编号不能复活"),5,6,{Revived,Cleared});
    const auto Replacement = Make(50,6,10,30);
    Reject(TEXT("不能通过快照遗漏删除记录"),INDEX_NONE,6,{Floor,Other,Cleared,Replacement});
    if (!TestTrue(TEXT("整组清理和原位重建使用独立编号"),
        ApplyRecords(Current,Revision,5,6,{Replacement,Cleared}) == EApply::Applied &&
        Current.Num() == 5 && Current[1].bRemoved && Current[3].bRemoved &&
        !Current[3].GroupId && Current[4].Id == 50)) return false;

    auto Next = Make(60,7,50,50);
    Next.AssemblyPath = {60,1,2};
    const auto Invalid = [&](const TCHAR* Label, auto Change)
    {
        auto Bad = Next;
        Change(Bad);
        Reject(Label,6,7,{Bad});
    };
    Invalid(TEXT("构件编号非法"),[](auto& P) { P.Id = 0; });
    Invalid(TEXT("构件类型非法"),[](auto& P) { P.Kind = EPart(255); });
    Invalid(TEXT("不能提交空构件"),[](auto& P) { P.Kind = EPart::None; });
    Invalid(TEXT("无效坐标基准"),[](auto& P) { P.FloorId = 50; });
    Invalid(TEXT("无效残件组引用"),[](auto& P) { P.GroupId = 30; });
    Invalid(TEXT("组号必须是最小成员"),[](auto& P) { P.GroupId = 61; });
    Invalid(TEXT("删除件不得同时在残件组"),[](auto& P) { P.bRemoved = true; P.GroupId = 60; });
    Invalid(TEXT("接地数量不能超过实际碰撞盒数"),[](auto& P) { P.Contacts = 2; });
    Invalid(TEXT("材质必须有效"),[](auto& P) { P.Spec.Material = 255; });
    Invalid(TEXT("长度必须有限"),[](auto& P) { P.Spec.EndCm = std::numeric_limits<double>::infinity(); });
    Invalid(TEXT("接头不能引用自己"),[](auto& P) { P.HostId = 60; });
    Invalid(TEXT("缺失接头另一端"),[](auto& P) { P.HostId = 99; });
    Invalid(TEXT("同一断边不可重复"),[](auto& P) { P.BrokenSupports = {50,50}; });
    Invalid(TEXT("副接点不得重复主接点"),[](auto& P) { P.LinkId = 50; });
    Invalid(TEXT("不能漏传现场接面"),[](auto& P) { P.HostId = 0; });
    Invalid(TEXT("子组编号不可逆序"),[](auto& P) { P.AssemblyPath = {60,3,2}; });
    Reject(TEXT("有效记录后遇到穿插仍不提交"),6,7,{Next,Make(70,7,50,50)});
    auto Moved = Replacement;
    Moved.Revision = 7;
    Moved.Spec.Material = 2;
    Reject(TEXT("同编号不可偷换材质"),6,7,{Moved});
    Moved.Spec.Material = 1;
    Moved.FloorId = 30;
    Reject(TEXT("不能改挂到另一合法基准"),6,7,{Moved});
    auto Shifted = Floor;
    Shifted.Revision = 7;
    Shifted.Floor.AddToTranslation(FVector(10,0,0));
    Reject(TEXT("不能移动已有坐标基准"),6,7,{Shifted});
    TestTrue(TEXT("异常消息后仍可接受原始更新及嵌套组"),
        ApplyRecords(Current,Revision,6,7,{Next}) == EApply::Applied && Current.Last().AssemblyPath == Next.AssemblyPath);
    TArray<FGHPlacedPart> Fresh;
    int32 NewRevision = INDEX_NONE;
    TestTrue(TEXT("新场景使用独立记录和游标，可再次从原编号开始"),
        ApplyRecords(Fresh,NewRevision,INDEX_NONE,1,{Floor}) == EApply::Applied &&
        Fresh.Num() == 1 && NewRevision == 1 && Revision == 7);

    FGHBuildTuning Settings;
    Settings.SnapExitCm = -1;
    Settings.ContactSkinCm = std::numeric_limits<double>::quiet_NaN();
    Settings.FreeDepthCm = 999.;
    Settings.SnapDepthCm = 20.;
    Settings.Normalize();
    TestTrue(TEXT("配置边界和非有限值归一化"), Settings.SnapExitCm == Settings.SnapEnterCm &&
        Settings.ContactSkinCm == FGHBuildTuning{}.ContactSkinCm);
    TestTrue(TEXT("拼接探深不得小于独立探深，二者都不超过八米"),
        Settings.FreeDepthCm == 800. && Settings.SnapDepthCm == 800.);
    return true;
}
#endif
