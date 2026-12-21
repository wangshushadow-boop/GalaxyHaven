#include "Building/GHHomeBuilding.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Algo/Count.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHWallGrid20Test, "GalaxyHaven.GameTools.WallGrid20",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext |
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHWallGrid20Test::RunTest(const FString&)
{
    using namespace GH::Building;
    using namespace GH::Building::Wall;
    constexpr int32 Mid = 12 * 36 + 18;
    TArray<uint8> Cells;
    for (int32 I = 0; I < Count; ++I) Cells.Add(Original(I));
    TestTrue(TEXT("二十厘米模数、原墙边界和两格梁座"), Algo::Count(Cells, uint8(1)) == 260 &&
        CellCenter(8).Y == -190. && CellCenter(27).Y == 190. && Top(Cells) &&
        CellCenter(Mid-1).Y == -10. && CellCenter(Mid).Y == 10.);
    for (int32 I : {Mid - 1, Mid})
    {
        Cells[I] = 0;
        TestFalse(TEXT("梁座缺任意一格失效"), Top(Cells));
        Cells[I] = 1;
    }

    for (auto Opening : {EOpening::Door, EOpening::Arch, EOpening::Window, EOpening::Round})
    {
        TArray<uint8> Left, Right;
        TArray<TArray<uint8>> Islands;
        const FVector A(0,-70,0), B(0,70,0);
        if (!TestTrue(TEXT("镜像准星在半格处等距取整"),
            Edit({},A,A,EStroke::Cut,Left,Islands,Opening) &&
            Edit({},B,B,EStroke::Cut,Right,Islands,Opening))) return false;
        for (int32 I = 0; I < Count; ++I)
            if (Left[I] != Right[(I / Columns + 1) * Columns - 1 - I % Columns])
                return TestTrue(TEXT("开口左右对称"), false);
    }

    TArray<FPiece> House;
    House.SetNum(4);
    for (int32 I = 0; I < House.Num(); ++I)
    {
        House[I].Id = I + 1;
        House[I].FloorId = 1;
    }
    House[1].Kind = EPart::Deck;
    House[2].Kind = EPart::Deck;
    House[2].Level = 1;
    House[2].HostId = 2;
    House[3].Kind = EPart::Wall;
    House[3].Level = 1;
    House[3].HostId = 2;
    FPiece Preview;
    const FVector Foot(0,10,-120);
    PlanWall(House,3,Foot,Foot,EStroke::Line,Preview,nullptr,0);
    TestTrue(TEXT("三楼墙起笔使用二楼承载板，同槽一楼不抢位"),
        Preview.Level == 2 && Preview.HostId == 3 && Preview.Pose().GetLocation().Z == 770.);
    House[2].Level = 5;
    PlanWall(House,3,Foot,Foot,EStroke::Line,Preview,nullptr,0);
    TestTrue(TEXT("第七层墙由实际承载板定位"), Preview.Level == 6 && Preview.HostId == 3 &&
        Preview.Pose().GetLocation().Z == 2050.);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHDrillSeamsTest, "GalaxyHaven.GameTools.DrillSeams",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext |
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHDrillSeamsTest::RunTest(const FString&)
{
    using namespace GH::Building;
    TArray<FPiece> House;
    House.SetNum(4);
    for (int32 I = 0; I < House.Num(); ++I)
    {
        House[I].Id = I + 1;
        House[I].FloorId = 1;
    }
    House[0].Kind = EPart::Wall;
    House[1].Kind = EPart::Post;
    House[2].Kind = EPart::Post;
    House[2].Slot = 3;
    House[3].Kind = EPart::Beam;
    const auto Filled = [&](double Y)
    {
        const auto Shapes = House[0].CollisionBoxes();
        int32 N = 0;
        for (const auto& Box : Shapes)
            N += FBox::BuildAABB(Box.Center,Box.Extent).IsInside(FVector(0,Y,160));
        return N;
    };
    TArray<int32> Changed;
    Wall::RefreshCovers(House,&Changed);
    TestTrue(TEXT("两柱一梁完全接管封边"), Changed == TArray<int32>{0} && !Filled(-190) && !Filled(10) && !Filled(190));
    House[3].Drill.Remaining = .5f;
    Wall::RefreshCovers(House);
    TestFalse(TEXT("切削后不补回梁体"), bool(Filled(10)));
    House[3].bRemoved = true;
    Wall::RefreshCovers(House);
    TestTrue(TEXT("拆梁仅恢复跨内封边"), !Filled(-190) && Filled(10) == 1 && !Filled(190));
    House[1].bRemoved = true;
    Wall::RefreshCovers(House);
    TestTrue(TEXT("拆右柱仅恢复对应封边"), !Filled(-190) && Filled(190) == 1);
    House[2].bRemoved = true;
    Wall::RefreshCovers(House);
    TestTrue(TEXT("拆左柱恢复等高封边，未重复计重"), Filled(-190) == 1 && House[0].MassKg() == 560.);
    const FVector Cap(0,10,160);
    FPiece Preview;
    const int32 Owner = 12 * Wall::Columns + 18;
    TestTrue(TEXT("上下两行封边只擦除一个顶格"),
        PlanWall(House,1,Cap,Cap-FVector(0,0,20),Wall::EStroke::Erase,Preview,nullptr) == EPlacement::Ready &&
        Preview.Cells[Owner] && Algo::Count(Preview.Cells, uint8(1)) == 1);
    TestTrue(TEXT("只扫过封边时切除对应的顶格"),
        PlanWall(House,1,Cap,Cap,Wall::EStroke::Cut,Preview,nullptr) == EPlacement::Ready &&
        Preview.Cells[Owner-2] && Preview.Cells[Owner+2]);
    const FVector Cut = House[0].Pose().TransformPosition(Cap);
    FWallEdit Plan;
    if (!TestTrue(TEXT("命中封边只破坏所属顶格"),
        PlanBlast(House,Cut,1.,Plan,1) == EPlacement::Ready && Plan.Pending.Num() == 4 &&
        Algo::Count(Plan.Pending[0].Cells, uint8(1)) == 259)) return false;
    House = MoveTemp(Plan.Pending);
    Wall::RefreshCovers(House);
    TestTrue(TEXT("余墙仍封口，梁座断开"), !Filled(10) && Filled(-10) == 1 && !Wall::Top(House[0].Cells));

    // 相邻两墙的交点在同一物理位置。非默认封口侧的实格及切口优先，另一行仍只封一次。
    for (int32 Rotation : {0,12})
    {
        TArray<FPiece> Corner;
        Corner.SetNum(3);
        for (int32 I = 0; I < Corner.Num(); ++I)
        {
            Corner[I].Id = I + 1;
            Corner[I].FloorId = 1;
            if (!I) continue;
            Corner[I].Kind = EPart::Wall;
            Corner[I].Slot = I - 1;
            Corner[I].Rotation = Rotation;
        }
        auto& Side = Corner[2];
        Side.WallId = Side.Id;
        for (int32 I = 0; I < Wall::Count; ++I) Side.Cells.Add(Wall::Original(I));
        const int32 Real = 13 * Wall::Columns + (Rotation ? 27 : 8);
        Side.Cells[Real] = 1;
        const FVector Local = Wall::CellCenter(Real);
        const FVector World = Side.Pose().TransformPosition(Local);
        const auto CountAt = [&](const FPiece& Part, FVector Position)
        {
            const FVector P = Part.Pose().InverseTransformPosition(Position);
            int32 N = 0;
            for (const auto& Box : Part.CollisionBoxes())
                N += FBox::BuildAABB(Box.Center,Box.Extent).IsInside(P);
            return N;
        };
        Wall::RefreshCovers(Corner);
        if (!TestTrue(TEXT("外角实格接管当前行封边，另一行不变"),
            CountAt(Corner[1],World) == 0 && CountAt(Side,World) == 1 &&
            CountAt(Corner[1],World + FVector(0,0,20)) == 1 && CountAt(Side,World + FVector(0,0,20)) == 0 &&
            PlanBlast(Corner,World,1.,Plan,3) == EPlacement::Ready)) return false;
        Wall::RefreshCovers(Plan.Pending);
        const auto& Damaged = Plan.Pending[2];
        TestTrue(TEXT("上扩实格被钻穿后保留原顶格，两面墙都不能封住缺口"),
            !CountAt(Plan.Pending[1],World) && !CountAt(Damaged,World) && Wall::Top(Damaged.Cells) &&
            Damaged.Cells[Real - Wall::Columns] && Damaged.WallCoverCuts == (uint64(1) << (Rotation ? 19 : 0)));
        FWallEdit Repair;
        if (!TestTrue(TEXT("重新砌回实格后清除局部缺口"),
            PlanWall(Plan.Pending,3,Local,Local,Wall::EStroke::Line,Preview,&Repair) == EPlacement::Ready &&
            !Repair.Pending[2].WallCoverCuts && Repair.Pending[2].Cells[Real])) return false;
        Wall::RefreshCovers(Repair.Pending);
        TestTrue(TEXT("修复后没有双层外角"), !CountAt(Repair.Pending[1],World) && CountAt(Repair.Pending[2],World) == 1);
    }
    return true;
}
#endif
