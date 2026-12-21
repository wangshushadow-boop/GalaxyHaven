#include "Building/GHHomeBuilding.h"
#include "Building/GHBuildGeometry.h"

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
    const FVector Center = WallPiece.Pose().TransformPosition(FVector(0,10,0));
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

    // 两面墙和一根柱在旋转后的墙角相遇。逐格按三轴最近距离独立计算命中范围。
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
        const auto Point = Pose.InverseTransformPosition(Corner);
        for (int32 I = 0; I < Wall::Count; ++I)
        {
            const auto Delta = (Wall::CellCenter(I) - Point).GetAbs();
            const auto Gap = Delta - FVector(Wall::Thickness, Wall::CellWidth, Wall::CellHeight) * .5;
            Expected[I] = Wall::Original(I) && Gap.ComponentMax(FVector::ZeroVector).Size() > 110.;
        }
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
    // 同格叠伤，补墙只清除刷子范围内的损伤。完整实心墙在击穿前不分片、不减重。
    {
        auto Armored = Single;
        Armored[1].bStone = true;
        Armored[1].Surface = EGHWallSurface::Steel;
        const auto& Profile = Armored[1].WallProfile();
        const int32 Loss = WallBlastPower - Profile.BlastReduction;
        const int32 Hits = FMath::DivideAndRoundUp(Profile.MaxHP, Loss);
        const int32 Mid = Wall::OriginalRows / 2 * Wall::Columns + Wall::Columns / 2;
        const FVector Offset = Wall::CellCenter(Mid + 5);
        FWallEdit Strike;
        if (!TestTrue(TEXT("钢墙单格不直接击穿"), Hits > 1 &&
            PlanBlast(Armored,Center,1.,Strike) == EPlacement::Ready &&
            Armored[1].WallDamage.IsEmpty() && Strike.Pending[1].WallDamage.Num() == 1)) return false;
        Armored = MoveTemp(Strike.Pending);
        if (!TestTrue(TEXT("另一格独立受损"), PlanBlast(Armored,WallPiece.Pose().TransformPosition(Offset),1.,Strike) == EPlacement::Ready &&
            Strike.Pending[1].WallDamage.Num() == 2)) return false;
        FPiece Brush;
        FWallEdit Repair;
        if (!TestTrue(TEXT("修补未击穿的格子，保留远处伤痕"), PlanWall(Strike.Pending,20,Offset,Offset,
            Wall::EStroke::Patch,Brush,&Repair) == EPlacement::Ready && Repair.Pending[1].WallDamage.Num() == 1 &&
            Repair.Pending[1].WallDamage[0].Cell == Mid && !Repair.Pending[1].WallId)) return false;
        Armored = MoveTemp(Repair.Pending);
        for (int32 Hit = 1; Hit < Hits; ++Hit)
        {
            const auto& Target = Armored[1];
            if (!TestTrue(TEXT("按材质减伤累计且未击穿时重量不变"), Target.WallDamage.Num() == 1 &&
                Target.WallDamage[0].Damage == Loss * Hit && Target.Cells.IsEmpty() &&
                Target.MassKg() == Profile.MassKg && PlanBlast(Armored,Center,1.,Strike) == EPlacement::Ready)) return false;
            Armored = MoveTemp(Strike.Pending);
        }
        TestTrue(TEXT("达到阈值仅击穿命中的一格，质量按剩余格数计算"), Armored[1].WallDamage.IsEmpty() &&
            Armored[1].Cells.IsValidIndex(Mid) && !Armored[1].Cells[Mid] &&
            FMath::IsNearlyEqual(Armored[1].MassKg(), Profile.MassKg * 259. / 260.));
        TestTrue(TEXT("补洞后新格恢复满耐久"), PlanWall(Armored,20,{}, {},Wall::EStroke::Patch,Brush,&Repair) ==
            EPlacement::Ready && Repair.Pending[1].WallDamage.IsEmpty() && Repair.Pending[1].MassKg() == Profile.MassKg);
    }
    TestTrue(TEXT("球心距墙面恰好等于半径时只删中央一格"),
        PlanBlast(Single,Center + FVector(110 + Wall::Thickness / 2,0,0),110.,Edit) == EPlacement::Ready &&
        Edit.Changed == TArray<int32>{1} && FMath::IsNearlyEqual(Edit.Pending[1].MassKg(),560. * 259. / 260.));
    Reject(TEXT("不能把球投影成无限深的圆柱"), Single,Center + FVector(110.001 + Wall::Thickness / 2,0,0),110.,EPlacement::Miss);
    for (EPart Kind : {EPart::Post, EPart::Beam, EPart::Roof, EPart::Deck})
    {
        auto Long = Make(41, Kind);
        Long.Floor = Turn;
        const auto Half = Long.Extent();
        const FVector End = Long.Pose().TransformPosition(Half);
        TestTrue(TEXT("长件末端小范围爆破，预览和裁决均命中远离中心的实心体"),
            Geometry::BlastHits(Long,End,1.) && PlanBlast({Long},End,1.,Edit) == EPlacement::Ready &&
            Edit.Pending[0].bRemoved && Long.Fixed());
        const FVector Outside = Long.Pose().TransformPosition(Half + FVector(1,1,1));
        TestFalse(TEXT("盒角之外按球形而非包络判定"), Geometry::BlastHits(Long,Outside,1.));
        Reject(TEXT("未触及长件末端"), {Long}, Outside, 1., EPlacement::Miss);
    }
    const auto Open = Make(42, EPart::StairDeck);
    TestFalse(TEXT("楼梯开口不是实心目标"), Geometry::BlastHits(Open, Open.Pose().GetLocation(), 1.));
    Reject(TEXT("楼梯开口不受损"), {Open}, Open.Pose().GetLocation(), 1., EPlacement::Miss);
    Reject(TEXT("只命中地基不拆除"), {Floor},Floor.Pose().GetLocation(),110.,EPlacement::Miss);
    Reject(TEXT("零半径"), Single,Center,0.);
    Reject(TEXT("负半径"), Single,Center,-1.);
    Reject(TEXT("非有限半径"), Single,Center,std::numeric_limits<double>::infinity());
    FVector Bad = Center;
    Bad.Y = std::numeric_limits<double>::quiet_NaN();
    Reject(TEXT("非有限球心"), Single,Bad,110.);
    Reject(TEXT("重复构件编号拒绝整批"), {Floor,WallPiece,WallPiece},Center,110.);

    // 同一面墙的两片独立窄柱分别占第 13 列和 17–18 列。球心对准右柱第 18 列，一次产生两个新顶片。
    TArray<FPiece> Strips{Floor,WallPiece,Make(21,EPart::Wall),Make(30,EPart::Beam),
        Make(40,EPart::Post),Make(80,EPart::Wall)};
    for (int32 I : {1,2})
    {
        Strips[I].WallId = 20;
        Strips[I].Cells.Init(0, Wall::Count);
        for (int32 Row = 0; Row <= 12; ++Row)
        {
            Strips[I].Cells[Row * Wall::Columns + (I == 1 ? 13 : 17)] = 1;
            if (I == 2) Strips[I].Cells[Row * Wall::Columns + 18] = 1;
        }
    }
    Strips[3].BrokenSupports.Add(21);
    Strips[5].WallId = 20;
    Strips[5].bRemoved = true;
    Strips[5].Cells = Strips[2].Cells;
    if (!TestTrue(TEXT("同墙多片共用一次分组，梁的断边迁至新顶片，编号越过删除历史"),
        PlanBlast(Strips,Center,95.,Edit) == EPlacement::Ready && Edit.Pending.Num() == 8 &&
        Edit.Changed == TArray<int32>{1,2,3,6,7} && Edit.Pending[3].BrokenSupports == TArray<int32>{82} &&
        Edit.Pending[6].Id == 81 && Edit.Pending[7].Id == 82 && Edit.Pending[6].WallId == 20 &&
        Edit.Pending[7].WallId == 20 && DetachedGroups(Edit.Pending,10) == FGroups{{81},{82}} &&
        Strips[3].BrokenSupports == TArray<int32>{21})) return false;
    for (int32 I : {1,2})
    {
        const auto& Lower = Edit.Pending[I];
        const auto& Upper = Edit.Pending[I+5];
        // 左柱最近面距球心 90 厘米，半弦长约 30.4 厘米，中央五行被切除。
        const double Mass = 560. * (I == 1 ? 4. : 2.) / Wall::OriginalCount;
        TestTrue(TEXT("两侧按实际切除量保留上下材料和质量"),
            Floor.Supports(Lower) && !Floor.Supports(Upper) &&
            FMath::IsNearlyEqual(Lower.MassKg(),Mass) && FMath::IsNearlyEqual(Upper.MassKg(),Mass));
    }
    Strips[3].BrokenSupports.Reset();
    Strips[4].bRemoved = true;
    TestTrue(TEXT("接头完好时梁只随右侧顶片落下"),
        PlanBlast(Strips,Center,95.,Edit) == EPlacement::Ready &&
        DetachedGroups(Edit.Pending,10) == FGroups{{30,82},{81}});

    // 第一片能分配到最后一个编号，第二片失败时不能交出第一片的部分结果。
    Strips[5].Id = MAX_int32 - 1;
    Reject(TEXT("中途耗尽编号不提交"), Strips,Center,95.);
    TestTrue(TEXT("失败未改变原片"), Strips.Num() == 6 && Strips[1].Fixed() && Strips[2].Fixed() &&
        Strips[2].Cells == Strips[5].Cells);
    House[2].Cells = {1};
    Reject(TEXT("第二面墙格表残缺，先前墙与柱也不能提交"), House,Corner,110.);
    return true;
}
#endif
