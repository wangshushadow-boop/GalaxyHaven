#include "Building/GHHomeBuilding.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include <limits>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHBlastTest, "GalaxyHaven.GameTools.Blast",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext |
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHBlastTest::RunTest(const FString&)
{
    using namespace GH::Building;
    using FGroups = TArray<TArray<int32>>;
    const auto Make = [](int32 Id, EPart Kind, int32 Slot = 0)
    {
        FPiece P;
        P.Id = Id;
        P.FloorId = 10;
        P.Kind = Kind;
        P.Slot = Slot;
        return P;
    };
    const auto Floor = Make(10,EPart::Foundation);
    const auto WallPiece = Make(20,EPart::Wall);
    const FVector Center = WallPiece.Pose().GetLocation();
    FWallEdit Edit;
    const auto Reject = [&](const TCHAR* Label, const TArray<FPiece>& Parts, FVector Point, double Radius,
        EPlacement Expected = EPlacement::Invalid)
    {
        FWallEdit Previous;
        Previous.Pending = {Floor};
        Previous.Changed = {0};
        TestTrue(Label, PlanBlast(Parts,Point,Radius,Previous) == Expected &&
            Previous.Changed == TArray<int32>{0} && Previous.Pending.Num() == 1 &&
            Previous.Pending[0].Id == 10 && Previous.Pending[0].Fixed());
    };

    // 两面墙和一根柱在旋转后的墙角相遇。逐格从世界空间独立计算命中范围。
    TArray<FPiece> House{Floor,WallPiece,Make(30,EPart::Wall,1),Make(40,EPart::Post),
        Make(50,EPart::Beam),Make(60,EPart::Roof),Make(70,EPart::Wall),Make(80,EPart::Post)};
    House[6].GroupId = 70;
    House[7].bRemoved = true;
    const FTransform Turn(FQuat(FVector::RightVector,1.3), FVector(500,-600,95000));
    for (auto& P : House) P.Floor = Turn;
    const FVector Corner = Turn.TransformPosition(FVector(184,184,130));
    if (!TestTrue(TEXT("球形爆破同时切两面墙并拆柱，历史件不重复结算"),
        PlanBlast(House,Corner,110.,Edit) == EPlacement::Ready && Edit.Changed == TArray<int32>{1,2,3} &&
        Edit.Pending.Num() == House.Num() && Edit.Pending[3].bRemoved && Edit.Pending[6].GroupId == 70 &&
        !Edit.Pending[6].bRemoved && Edit.Pending[7].bRemoved && House[3].Fixed())) return false;
    for (int32 Index : {1,2})
    {
        auto& Part = Edit.Pending[Index];
        const auto Pose = House[Index].Pose();
        TArray<uint8> Expected;
        Expected.Init(0, Wall::Count);
        for (int32 I = 0; I < Wall::Count; ++I)
            Expected[I] = Wall::Original(I) && FVector::Distance(Pose.TransformPosition(Wall::CellCenter(I)),Corner) > 110.;
        TestTrue(TEXT("原墙仅删除球内格，剩余多盒对应一个构件"),
            Part.Id == House[Index].Id && Part.Cells == Expected && Wall::Valid(Part.Cells) &&
            Part.CollisionBoxes().Num() > 1 && House[Index].Cells.IsEmpty());
    }
    Reject(TEXT("相同爆破重放没有变化"), Edit.Pending, Corner,110.,EPlacement::Miss);
    TestTrue(TEXT("大范围可拆光墙柱梁顶，保留地基和动态残件"),
        PlanBlast(House,Corner,1000.,Edit) == EPlacement::Ready && Edit.Changed == TArray<int32>{1,2,3,4,5} &&
        Edit.Pending[0].Fixed() && Edit.Pending[1].bRemoved && Edit.Pending[2].bRemoved &&
        Edit.Pending[4].bRemoved && Edit.Pending[5].bRemoved && !Edit.Pending[6].bRemoved);

    const TArray<FPiece> Single{Floor,WallPiece};
    TestTrue(TEXT("球心距墙面恰好等于半径时只删中央一格"),
        PlanBlast(Single,Center + FVector(110,0,0),110.,Edit) == EPlacement::Ready &&
        Edit.Changed == TArray<int32>{1} && FMath::IsNearlyEqual(Edit.Pending[1].MassKg(),560. * 220. / 221.));
    Reject(TEXT("不能把球投影成无限深的圆柱"), Single,Center + FVector(110.001,0,0),110.,EPlacement::Miss);
    Reject(TEXT("只命中地基不拆除"), {Floor},Floor.Pose().GetLocation(),110.,EPlacement::Miss);
    Reject(TEXT("零半径"), Single,Center,0.);
    Reject(TEXT("负半径"), Single,Center,-1.);
    Reject(TEXT("非有限半径"), Single,Center,std::numeric_limits<double>::infinity());
    FVector Bad = Center;
    Bad.Y = std::numeric_limits<double>::quiet_NaN();
    Reject(TEXT("非有限球心"), Single,Bad,110.);
    Reject(TEXT("重复构件编号拒绝整批"), {Floor,WallPiece,WallPiece},Center,110.);

    // 同一面墙的两条独立窄柱分别占第 12 和 16 列。球心对准右柱中点，一次产生两个新顶片。
    TArray<FPiece> Strips{Floor,WallPiece,Make(21,EPart::Wall),Make(30,EPart::Beam),
        Make(40,EPart::Post),Make(80,EPart::Wall)};
    for (int32 I : {1,2})
    {
        Strips[I].WallId = 20;
        Strips[I].Cells.Init(0, Wall::Count);
        for (int32 Row = 0; Row <= 12; ++Row) Strips[I].Cells[Row * Wall::Columns + 8 + I * 4] = 1;
    }
    Strips[3].BrokenSupports.Add(21);
    Strips[5].WallId = 20;
    Strips[5].bRemoved = true;
    Strips[5].Cells = Strips[2].Cells;
    if (!TestTrue(TEXT("同墙多片共用一次分组，梁的断边迁至新顶片，编号越过删除历史"),
        PlanBlast(Strips,Center,110.,Edit) == EPlacement::Ready && Edit.Pending.Num() == 8 &&
        Edit.Changed == TArray<int32>{1,2,3,6,7} && Edit.Pending[3].BrokenSupports == TArray<int32>{82} &&
        Edit.Pending[6].Id == 81 && Edit.Pending[7].Id == 82 && Edit.Pending[6].WallId == 20 &&
        Edit.Pending[7].WallId == 20 && DetachedGroups(Edit.Pending,10) == FGroups{{81},{82}} &&
        Strips[3].BrokenSupports == TArray<int32>{21})) return false;
    for (int32 I : {1,2})
    {
        const auto& Lower = Edit.Pending[I];
        const auto& Upper = Edit.Pending[I+5];
        const double Mass = 560. * (I == 1 ? 3. : 1.) / Wall::OriginalCount;
        TestTrue(TEXT("两侧按实际切除量保留上下材料和质量"),
            Floor.Supports(Lower) && !Floor.Supports(Upper) &&
            FMath::IsNearlyEqual(Lower.MassKg(),Mass) && FMath::IsNearlyEqual(Upper.MassKg(),Mass));
    }
    Strips[3].BrokenSupports.Reset();
    Strips[4].bRemoved = true;
    TestTrue(TEXT("接头完好时梁只随右侧顶片落下"),
        PlanBlast(Strips,Center,110.,Edit) == EPlacement::Ready &&
        DetachedGroups(Edit.Pending,10) == FGroups{{30,82},{81}});

    // 第一片能分配到最后一个编号，第二片失败时不能交出第一片的部分结果。
    Strips[5].Id = MAX_int32 - 1;
    Reject(TEXT("中途耗尽编号不提交"), Strips,Center,110.);
    TestTrue(TEXT("失败未改变原片"), Strips.Num() == 6 && Strips[1].Fixed() && Strips[2].Fixed() &&
        Strips[2].Cells == Strips[5].Cells);
    House[2].Cells = {1};
    Reject(TEXT("第二面墙格表残缺，先前墙与柱也不能提交"), House,Corner,110.);
    return true;
}
#endif
