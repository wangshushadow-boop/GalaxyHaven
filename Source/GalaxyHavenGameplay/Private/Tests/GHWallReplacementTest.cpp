#include "Building/GHWallReplacement.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Algo/Count.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHWallReplacementTest, "GalaxyHaven.GameTools.WallReplacement",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext |
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHWallReplacementTest::RunTest(const FString&)
{
    using namespace GH::Building;
    const FTransform Frame(FRotator(45,15,0), FVector(5000,-2000,65000));
    const auto Part = [&](int32 Id, EPart Kind, int32 Slot = 0, int32 Host = 0)
    {
        FPiece P;
        P.Id = Id;
        P.Kind = Kind;
        P.FloorId = 1;
        P.Floor = Frame;
        P.Slot = Slot;
        P.HostId = Host;
        P.Level = Host ? 1 : 0;
        P.Rotation = Kind == EPart::Wall ? 12 : 0;
        return P;
    };

    const FPiece Base = Part(1,EPart::Foundation);
    const FPiece Wood = Part(2,EPart::Wall);
    const FPiece Beam = Part(3,EPart::Beam);
    FPiece New;
    FWallEdit Edit;
    const TArray<FPiece> Model{Base, Wood, Beam};
    if (!TestTrue(TEXT("保留翻面墙下的地基与上方的梁"),
        PlanWallReplacement(Model,2,false,New,&Edit,{},EGHWallSurface::Copper,9008) == EPlacement::Ready &&
        New.Surface == EGHWallSurface::Copper &&
        Edit.Pending.Num() == 4 && Edit.Pending[1].bRemoved && Edit.Pending[2].Id == Beam.Id &&
        Edit.Pending[3].Surface == New.Surface && Edit.Pending[3].WallDefinitionId == 9008 &&
        New.Id == 4 && New.bStone && !New.bDoorFrame && New.Pose().Equals(Wood.Pose()) &&
        New.MassKg() == 690. && New.Supports(Beam) && Base.Supports(New) &&
        Edit.Changed == TArray<int32>{1,3} && Model[1].Fixed())) return false;

    FWallEdit Cut;
    FPiece Mask;
    TestTrue(TEXT("加固墙开门洞继承材质，按实心格比例计重"),
        PlanWall(Edit.Pending,4,FVector::ZeroVector,FVector::ZeroVector,Wall::EStroke::Cut,
            Mask,&Cut,INDEX_NONE,Wall::EOpening::Door) == EPlacement::Ready && Cut.Pending[3].bStone &&
        Cut.Pending[3].Surface == EGHWallSurface::Copper && Cut.Pending[3].WallDefinitionId == 9008 &&
        FMath::IsNearlyEqual(Cut.Pending[3].MassKg(),690. * 144 / 221));
    TestTrue(TEXT("已替换的旧号和石墙均不可再升"),
        PlanWallReplacement(Edit.Pending,2,false,New) == EPlacement::Stale &&
        PlanWallReplacement(Edit.Pending,4,false,New) == EPlacement::NeedWholeWall);
    TestTrue(TEXT("门框缺少必保顶接头，拒绝时保留上一份差量"),
        PlanWallReplacement(Model,2,true,New,&Edit) == EPlacement::NeedSupport &&
        Edit.Pending.Last().bStone && Edit.Changed == TArray<int32>{1,3});

    TArray<FPiece> Bare{Base, Wood};
    TestTrue(TEXT("门框复用居中门洞，后续也不提供梁座"),
        PlanWallReplacement(Bare,2,true,New,&Edit) == EPlacement::Ready &&
        New.bDoorFrame && !New.bStone && New.WallId == 3 && New.Id == 3 &&
        Algo::Count(New.Cells,uint8(1)) == 144 && !New.Supports(Part(4,EPart::Beam)) && Base.Supports(New));
    Bare[1].WallId = 2;
    Bare[1].Cells = New.Cells;
    TestTrue(TEXT("切割墙不可整件替换"),
        PlanWallReplacement(Bare,2,false,New) == EPlacement::NeedWholeWall);
    for (int32 I = 0; I < Wall::Count; ++I) Bare[1].Cells[I] = Wall::Original(I);
    TestTrue(TEXT("补满原始格后允许改建石墙，新墙不引用旧墙编辑历史"),
        PlanWallReplacement(Bare,2,false,New,&Edit) == EPlacement::Ready && New.Id == 3 &&
        !New.WallId && New.Cells.IsEmpty() && New.bStone && Edit.Pending[1].bRemoved && Bare[1].WallId == 2);
    TestTrue(TEXT("补满木墙改门框，新门框使用自身编号"),
        PlanWallReplacement(Bare,2,true,New) == EPlacement::Ready && New.bDoorFrame && New.WallId == 3 &&
        Algo::Count(New.Cells,uint8(1)) == 144);
    Bare[1].bDoorFrame = true;
    TestTrue(TEXT("补满门框不能改为石墙"), PlanWallReplacement(Bare,2,false,New) == EPlacement::NeedWholeWall);
    Bare[1].bDoorFrame = false;
    Bare[1].Cells[Wall::ChunkSize-1] = 1;
    TestTrue(TEXT("存在延伸格不能整件改建"), PlanWallReplacement(Bare,2,true,New) == EPlacement::NeedWholeWall);
    Bare[1].Cells[Wall::ChunkSize-1] = 0;

    auto Damaged = Model;
    Damaged.Add(Part(4,EPart::Post,0));
    Damaged.Add(Part(5,EPart::Post,3));
    Damaged[3].JointDamageA = 50;
    TestTrue(TEXT("其他柱子能托梁也不能丢失必保连接"),
        PlanWallReplacement(Damaged,2,true,New) == EPlacement::NeedSupport);
    Damaged[1] = Bare[1];
    Damaged[2].BrokenSupports.Add(2);
    TestTrue(TEXT("迁移梁上已断边，未涉及的柱脚伤痕不变"),
        PlanWallReplacement(Damaged,2,false,New,&Edit) == EPlacement::Ready &&
        Edit.Pending[2].BrokenSupports == TArray<int32>{6} && !New.Supports(Edit.Pending[2]) &&
        Edit.Pending[3].JointDamageA == 50 && Damaged[2].BrokenSupports == TArray<int32>{2});

    auto Upper = Model;
    Upper.Append({Part(4,EPart::Post,0), Part(5,EPart::Post,2), Part(6,EPart::Deck),
        Part(7,EPart::Wall,0,6), Part(8,EPart::Beam,0,6)});
    TestTrue(TEXT("上层同槽只替换选中的墙，由真实楼板承重"),
        PlanWallReplacement(Upper,7,false,New,&Edit) == EPlacement::Ready && New.HostId == 6 &&
        New.Level == 1 && New.Id == 9 && New.Supports(Upper[7]) && !New.Supports(Beam) &&
        Upper[5].Supports(New) && !Base.Supports(New) && Edit.Pending[1].Fixed() && Edit.Pending[6].bRemoved);
    Upper[6].HostId = Base.Id;
    TestTrue(TEXT("不能跳过楼板直接借地基承重"),
        PlanWallReplacement(Upper,7,false,New) == EPlacement::NeedSupport);
    Upper[6] = Part(7,EPart::Wall);
    TestTrue(TEXT("原槽冲突拒绝"), PlanWallReplacement(Upper,2,false,New) == EPlacement::Occupied);
    Upper.Last().Id = MAX_int32;
    TestTrue(TEXT("编号耗尽时不提交"), PlanWallReplacement(Upper,2,false,New) == EPlacement::Invalid);

    // 三个接触点提供 26.25 kN。木墙连地基 24.304 kN，换石墙后 27.048 kN。
    TArray<FPiece> Weak{Base, Wood};
    Weak[0].Contacts = (1 << 1) | (1 << 6) | (1 << 8);
    FWallEdit Rejected;
    TestTrue(TEXT("增重导致地基超载时，试放和正式裁决都拒绝"),
        DetachedGroups(Weak,1,{},.35).IsEmpty() &&
        PlanWallReplacement(Weak,2,false,New,nullptr,.35) == EPlacement::Overload &&
        PlanWallReplacement(Weak,2,false,New,&Rejected,.35) == EPlacement::Overload &&
        Rejected.Pending.IsEmpty() && Rejected.Changed.IsEmpty() && Weak[1].Fixed());
    return true;
}
#endif
