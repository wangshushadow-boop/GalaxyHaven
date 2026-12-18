#include "Building/GHHomeBuilding.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Building/GHBuildingReplica.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHWallSupportTest, "GalaxyHaven.GameTools.WallSupport",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext |
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHWallSupportTest::RunTest(const FString&)
{
    using namespace GH::Building;
    using FGroups = TArray<TArray<int32>>;
    const auto Make = [](int32 Id, EPart Kind)
    {
        FPiece Part;
        Part.Id = Id;
        Part.Kind = Kind;
        Part.FloorId = 10;
        Part.Floor = FTransform(FQuat(FVector::RightVector, 1.9), FVector(1500,0,95500));
        return Part;
    };
    const TArray<FPiece> House{Make(10, EPart::Foundation), Make(20, EPart::Wall)};
    const FVector Bottom(0,0,-130), Ceiling(0,0,130), Left(0,-168,0), Right(0,168,0);
    FPiece Preview;
    FWallEdit Split;
    if (!TestTrue(TEXT("竖切按原墙编号提交两个变化下标"),
        PlanWall(House,20,Bottom,Ceiling,Wall::EStroke::Cut,Preview,&Split) == EPlacement::Ready &&
        Split.Pending.Num() == 3 && Split.Changed.Num() == 2 &&
        Split.Changed.Contains(1) && Split.Changed.Contains(2))) return false;
    const auto& Sides = Split.Pending;
    const auto Gap = Preview.Cells;
    TestTrue(TEXT("两侧共享原墙槽并独立落地，原始整墙不变"),
        Sides[1].Id == 20 && Sides[2].Id == 21 && Sides[1].WallId == 20 && Sides[2].WallId == 20 &&
        Sides[1].Slot == Sides[2].Slot && Sides[1].Fixed() && Sides[2].Fixed() &&
        Sides[0].Supports(Sides[1]) && Sides[0].Supports(Sides[2]) && DetachedGroups(Sides,10).IsEmpty() &&
        House[1].Cells.IsEmpty() && !House[1].WallId && House[1].Fixed());
    TestTrue(TEXT("两侧余量与实际切除量合计等于整墙质量"),
        Gap.Num() == Wall::Count && FMath::IsNearlyEqual(Wall::Fraction(Gap) * Wall::OriginalCount, 65.) &&
        FMath::IsNearlyEqual(Sides[1].MassKg(), 560. * 78. / Wall::OriginalCount) &&
        FMath::IsNearlyEqual(Sides[1].MassKg() + Sides[2].MassKg() + Preview.MassKg(), House[1].MassKg()));
    auto Candidate = Make(0, EPart::Wall);
    TestTrue(TEXT("同槽多片仍拒绝重复放整墙"),
        PlanStructure(Sides,FVector(184,0,0),0,Candidate) == EPlacement::Occupied);

    // 重放同一次切割、选错墙或编号耗尽，均不可修改原件或提交半次变化。
    const auto First = Sides[1].Cells;
    const auto Second = Sides[2].Cells;
    FWallEdit Rejected;
    TestTrue(TEXT("重复切割和错误目标保持原件不变"),
        PlanWall(Sides,20,Bottom,Ceiling,Wall::EStroke::Cut,Preview,&Rejected) != EPlacement::Ready &&
        PlanWall(Sides,10,Bottom,Ceiling,Wall::EStroke::Cut,Preview,&Rejected) != EPlacement::Ready &&
        Rejected.Changed.IsEmpty() && Rejected.Pending.IsEmpty() && Sides[1].Fixed() && Sides[2].Fixed() &&
        Sides[1].Cells == First && Sides[2].Cells == Second);
    auto Exhausted = House;
    Exhausted.Last().Id = MAX_int32;
    TestTrue(TEXT("分裂时没有可用新编号则整次拒绝"),
        PlanWall(Exhausted,MAX_int32,Bottom,Ceiling,Wall::EStroke::Cut,Preview,&Rejected) == EPlacement::Invalid &&
        Rejected.Pending.IsEmpty() && Exhausted[1].Cells.IsEmpty() && Exhausted[1].Fixed());

    FWallEdit Merged;
    if (!TestTrue(TEXT("补回缺口，保留原编号并为另一片留下删除历史"),
        PlanWall(Sides,20,Bottom,Ceiling,Wall::EStroke::Patch,Preview,&Merged) == EPlacement::Ready && Preview.Cells == Gap &&
        Merged.Pending.Num() == 3 && Merged.Pending[1].Id == 20 && Merged.Pending[1].Fixed() &&
        FMath::IsNearlyEqual(Merged.Pending[1].MassKg(),560.) && Merged.Pending[2].bRemoved &&
        Merged.Changed.Num() == 2 && Merged.Changed.Contains(1) && Merged.Changed.Contains(2) &&
        DetachedGroups(Merged.Pending,10).IsEmpty())) return false;
    FWallEdit Again;
    TestTrue(TEXT("再次分裂不复用已删除的构件编号"),
        PlanWall(Merged.Pending,20,Bottom,Ceiling,Wall::EStroke::Cut,Preview,&Again) == EPlacement::Ready &&
        Again.Pending.Num() == 4 && Again.Pending[2].bRemoved && Again.Pending[3].Id == 22 &&
        Again.Pending[3].WallId == 20 && Again.Pending[3].Cells == Second);

    auto Framed = House;
    Framed.Add(Make(30, EPart::Beam));
    FWallEdit Cut;
    if (!TestTrue(TEXT("带梁横切，保留底片编号"), DetachedGroups(Framed,10).IsEmpty() &&
        PlanWall(Framed,20,Left,Right,Wall::EStroke::Cut,Preview,&Cut) == EPlacement::Ready &&
        Cut.Pending.Num() == 4 && Cut.Pending[1].Id == 20 && Cut.Pending[3].Id == 31 &&
        Cut.Pending[0].Supports(Cut.Pending[1]) && !Cut.Pending[0].Supports(Cut.Pending[3]))) return false;
    TestTrue(TEXT("梁接头落在顶片，梁与顶片只形成一组"),
        !Cut.Pending[1].Supports(Cut.Pending[2]) && Cut.Pending[3].Supports(Cut.Pending[2]) &&
        DetachedGroups(Cut.Pending,10) == FGroups{{30,31}});
    // 先断开梁墙接头，由角柱单独支撑梁。横切不能把断开的接头接回新顶片。
    Framed.Add(Make(40, EPart::Post));
    Framed[2].BrokenSupports.Add(20);
    if (!TestTrue(TEXT("断边迁移到新顶片并随增量提交，梁留在角柱上"),
        DetachedGroups(Framed,10).IsEmpty() &&
        PlanWall(Framed,20,Left,Right,Wall::EStroke::Cut,Preview,&Cut) == EPlacement::Ready && Cut.Pending.Num() == 5 &&
        Cut.Pending[2].BrokenSupports == TArray<int32>{41} && Cut.Changed.Contains(2) &&
        !Cut.Pending[4].Supports(Cut.Pending[2]) && DetachedGroups(Cut.Pending,10) == FGroups{{41}} &&
        Framed[2].BrokenSupports == TArray<int32>{20})) return false;

    // 同一顶片刚移交与已清理两种情况下，补墙均不能把梁接回。撤下唯一的角柱后梁应单独掉落。
    auto Released = Cut.Pending;
    for (bool bCleared : {false, true})
    {
        Released[4].GroupId = bCleared ? 0 : 41;
        Released[4].bRemoved = bCleared;
        FWallEdit Repair;
        if (!TestTrue(bCleared ? TEXT("清理顶片后补回仍保留断边") : TEXT("移交顶片后补回仍保留断边"),
            PlanWall(Released,20,Bottom,Ceiling,Wall::EStroke::Patch,Preview,&Repair) == EPlacement::Ready &&
            Repair.Pending.Num() == 5 && Repair.Changed.Contains(2) && Wall::Top(Repair.Pending[1].Cells) &&
            Repair.Pending[2].BrokenSupports == TArray<int32>{20} && !Repair.Pending[1].Supports(Repair.Pending[2]) &&
            Released[2].BrokenSupports == TArray<int32>{41})) return false;
        Repair.Pending[3].bRemoved = true;
        TestTrue(TEXT("拆柱后断开的梁不可借补墙悬挂"), DetachedGroups(Repair.Pending,10) == FGroups{{30}});
    }
    // 同一槽位的另一面新墙不受原墙历史断边影响，后续延伸也不再重映射那条断边。
    Released[1].bRemoved = true;
    FWallEdit NewWall, Extended;
    const int32 JointCell = 12 * Wall::Columns + Wall::Columns / 2;
    const FVector Cap = Wall::CellCenter(JointCell), Extra = Wall::CellCenter(JointCell + 1);
    TestTrue(TEXT("原槽重建和延伸不继承上一面墙的断边"),
        PlanWall(Released,10,Bottom,Cap,Wall::EStroke::Line,Preview,&NewWall,0) == EPlacement::Ready &&
        PlanWall(NewWall.Pending,42,Extra,Extra,Wall::EStroke::Line,Preview,&Extended) == EPlacement::Ready &&
        Extended.Pending.Num() == 6 && Extended.Pending[5].WallId == 42 &&
        Extended.Pending[2].BrokenSupports == TArray<int32>{41} && Extended.Pending[5].Supports(Extended.Pending[2]));

    FWallEdit Notch, Restored;
    TestTrue(TEXT("挖掉再补回梁下的顶格，不能修复先前已断开的接头"),
        PlanWall(Framed,20,Ceiling,Ceiling,Wall::EStroke::Cut,Preview,&Notch) == EPlacement::Ready &&
        Notch.Pending[2].BrokenSupports == TArray<int32>{20} &&
        PlanWall(Notch.Pending,20,Ceiling,Ceiling,Wall::EStroke::Patch,Preview,&Restored) == EPlacement::Ready &&
        Wall::Top(Restored.Pending[1].Cells) && !Restored.Pending[1].Supports(Restored.Pending[2]));

    // 将真实规划结果按 G3 的记录格式提交，先送右片，验证引用与占位的整批校验。
    const auto Record = [](const FPiece& P, int32 Revision, const FGHPlacedPart* Old = nullptr)
    {
        FGHPlacedPart R;
        R.Id = P.Id;
        R.FloorId = P.FloorId;
        R.Revision = Revision;
        R.Kind = uint8(P.Kind);
        R.Slot = uint8(P.Slot);
        R.Floor = P.Floor;
        R.FoundationDepth = P.FoundationDepth;
        R.Contacts = P.Contacts;
        R.bRemoved = P.bRemoved;
        R.GroupId = P.GroupId;
        R.WallId = P.WallId;
        R.Cells = P.Cells;
        R.BrokenSupports = P.BrokenSupports;
        PackWall(R, Old);
        return R;
    };
    TArray<FGHPlacedPart> Current;
    int32 Version = INDEX_NONE;
    if (!TestTrue(TEXT("快照允许同一原墙的两个独立静态片段"),
        ApplyRecords(Current,Version,INDEX_NONE,1,{Record(Sides[2],1),Record(Sides[0],1),Record(Sides[1],1)})
            == EApply::Applied && Current.Num() == 3 && Current[1].Cells == First && Current[2].Cells == Second))
        return false;
    const auto Previous = Current;
    const auto RejectBatch = [&](const TCHAR* Label, int32 Base, TConstArrayView<FGHPlacedPart> Batch)
    {
        const auto Result = ApplyRecords(Current,Version,Base,2,Batch);
        bool bSame = Version == 1 && Current.Num() == Previous.Num();
        for (int32 I = 0; bSame && I < Previous.Num(); ++I)
            bSame = FGHPlacedPart::StaticStruct()->CompareScriptStruct(&Previous[I], &Current[I], 0);
        TestTrue(Label, Result == EApply::NeedSnapshot && bSame);
    };
    auto Shifted = Record(Merged.Pending[1],2);
    Shifted.Floor.AddToTranslation(FVector(0,0,300));
    RejectBatch(TEXT("拒绝原墙与地基坐标系脱离的快照"), INDEX_NONE,
        {Record(Sides[0],1),Shifted,Record(Merged.Pending[2],2)});
    auto Moved = Sides;
    Moved[1].Slot = Moved[2].Slot = 1;
    RejectBatch(TEXT("根片与子片同时改槽的增量整批拒绝"), 1,
        {Record(Moved[1],2,&Previous[1]),Record(Moved[2],2,&Previous[2])});
    RejectBatch(TEXT("根片与子片同时改槽的快照整批拒绝"), INDEX_NONE,
        {Record(Sides[0],1),Record(Moved[1],2),Record(Moved[2],2)});
    const auto Reject = [&](const TCHAR* Label, auto Change)
    {
        auto Bad = Previous[2];
        Bad.Revision = 2;
        Change(Bad);
        PackWall(Bad, &Previous[2]);
        RejectBatch(Label, 1, {Record(Sides[0],2),Bad});
    };
    Reject(TEXT("空白片段不提交"), [](auto& P) { P.Cells.Init(0, Wall::Count); });
    Reject(TEXT("单条记录含两片不提交"), [](auto& P) { P.Cells[0] = 1; });
    Reject(TEXT("与同墙静态分片重叠不提交"), [&](auto& P) { P.Cells = First; });
    Reject(TEXT("已经相连的两片不可重复记录"), [](auto& P)
    {
        for (int32 I = 14; I <= 18; ++I) P.Cells[I] = 1;
    });
    Reject(TEXT("擅自更换原墙编号不提交"), [](auto& P) { P.WallId = P.Id; });
    Reject(TEXT("与原墙槽位不一致不提交"), [](auto& P) { P.Slot = 1; });
    Reject(TEXT("非墙件不得携带墙体格表"), [](auto& P) { P.Kind = uint8(EPart::Beam); });
    auto Sequential = Current;
    int32 SequentialVersion = Version;
    TestTrue(TEXT("拒绝非法增量后可正常提交合并结果"),
        ApplyRecords(Sequential,SequentialVersion,1,2,
            {Record(Merged.Pending[1],2,&Previous[1]),Record(Merged.Pending[2],2,&Previous[2])})
            == EApply::Applied && SequentialVersion == 2 && Sequential[1].Cells == Merged.Pending[1].Cells &&
            Sequential[2].bRemoved);
    TestTrue(TEXT("改槽被拒后，完整快照可在原槽恢复相同的合并结果"),
        ApplyRecords(Current,Version,INDEX_NONE,2,
            {Record(Sides[0],1),Record(Merged.Pending[1],2),Record(Merged.Pending[2],2)})
            == EApply::Applied && Version == 2 && Current[1].Slot == 0 &&
            Current[1].Cells == Sequential[1].Cells && Current[2].bRemoved);
    return true;
}
#endif
