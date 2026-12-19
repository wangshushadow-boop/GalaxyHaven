#include "Building/GHHomeBuilding.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHGridSupportTest, "GalaxyHaven.GameTools.GridSupport",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext |
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHGridSupportTest::RunTest(const FString&)
{
    using namespace GH::Building;
    using Wall::EStroke;
    using FGroups = TArray<TArray<int32>>;
    const auto At = [](int32 Col, int32 Row) { return Wall::CellCenter(Row * Wall::Columns + Col); };
    const auto Mass = [](const FPiece& P, int32 Cells)
    {
        return FMath::IsNearlyEqual(P.MassKg(), 560. * Cells / Wall::OriginalCount);
    };
    FPiece Floor;
    Floor.Id = Floor.FloorId = 10;
    Floor.Floor = FTransform(FQuat(FVector::RightVector, 1.9), FVector(1500,0,95500));
    const TArray<FPiece> Site{Floor};
    const FVector Foot = At(8,0), Corner = At(8,16), Tip = At(24,16), OtherFoot = At(24,0);
    FPiece Preview;
    FWallEdit Post, Arm, Rejected;
    TestTrue(TEXT("地基空槽不能在半空起笔"),
        PlanWall(Site,10,Corner,Tip,EStroke::Line,Preview,&Rejected,0) != EPlacement::Ready &&
        Rejected.Pending.IsEmpty() && Rejected.Changed.IsEmpty() && Site.Num() == 1);
    if (!TestTrue(TEXT("从地基边缘向上铺设，首次分配原墙编号"),
        PlanWall(Site,10,Foot,Corner,EStroke::Line,Preview,&Post,0) == EPlacement::Ready &&
        Post.Pending.Num() == 2 && Post.Changed == TArray<int32>{1} && Post.Pending[1].Id == 11 &&
        Post.Pending[1].WallId == 11 && Post.Pending[1].Slot == 0 && Post.Pending[1].Floor.Equals(Floor.Floor) &&
        Floor.Supports(Post.Pending[1]) && Mass(Post.Pending[1],17))) return false;
    if (!TestTrue(TEXT("倒 L 顶部从第八列跨至第二十四列，重叠端点不重复计量"),
        PlanWall(Post.Pending,11,Corner,Tip,EStroke::Line,Preview,&Arm) == EPlacement::Ready &&
        Arm.Pending.Num() == 2 && Arm.Changed == TArray<int32>{1} && Arm.Pending[1].Id == 11 &&
        Mass(Preview,16) && Mass(Arm.Pending[1],33) && DetachedGroups(Arm.Pending,10).IsEmpty())) return false;

    // 从左脚逐格向上，再逐格向右，检查每个中间状态都能提交且保持同一编号。
    auto Steps = Site;
    for (int32 I = 0; I < 33; ++I)
    {
        const FVector Point = I <= 16 ? At(8,I) : At(8 + I - 16,16);
        FWallEdit One;
        if (!TestTrue(TEXT("逐格点建只新增一个有支撑的格子"),
            PlanWall(Steps,I ? 11 : 10,Point,Point,EStroke::Line,Preview,&One,I ? INDEX_NONE : 0)
                == EPlacement::Ready && One.Pending.Num() == 2 && One.Pending[1].Id == 11 &&
            One.Pending[1].WallId == 11 && Mass(Preview,1) && Mass(One.Pending[1],I+1))) return false;
        Steps = MoveTemp(One.Pending);
    }
    auto Whole = Floor;
    Whole.Kind = EPart::Wall;
    TestTrue(TEXT("点建与拖建相同，整墙和新起笔均不可抢占该槽"),
        Steps[1].Cells == Arm.Pending[1].Cells &&
        PlanStructure(Steps,FVector(184,0,0),0,Whole) == EPlacement::Occupied &&
        PlanWall(Steps,10,OtherFoot,Tip,EStroke::Line,Preview,&Rejected,0) == EPlacement::Occupied);
    TestTrue(TEXT("悬空延伸被拒绝，原来倒 L 的材料和支撑不变"),
        PlanWall(Steps,11,At(20,8),At(24,8),EStroke::Line,Preview,&Rejected) != EPlacement::Ready &&
        Rejected.Pending.IsEmpty() && Rejected.Changed.IsEmpty() && Steps[1].Cells == Arm.Pending[1].Cells &&
        Steps[1].Fixed() && DetachedGroups(Steps,10).IsEmpty());

    // 两次切除完全相同的左柱第七行，唯一差异是第二次预先从右端加了完整支撑。
    FWallEdit Arch, Direct, Braced;
    if (!TestTrue(TEXT("从右脚框选补齐第二根支撑，顶端相接后仍属同一片"),
        PlanWall(Arm.Pending,11,OtherFoot,Tip,EStroke::Fill,Preview,&Arch) == EPlacement::Ready &&
        Arch.Pending.Num() == 2 && Arch.Pending[1].Id == 11 && Mass(Preview,16) &&
        Mass(Arch.Pending[1],49) && DetachedGroups(Arch.Pending,10).IsEmpty())) return false;
    const FVector Gap = At(8,7);
    if (!TestTrue(TEXT("直接切断左柱，底部七格保留原编号，上部二十五格整组脱落"),
        PlanWall(Arm.Pending,11,Gap,Gap,EStroke::Erase,Preview,&Direct) == EPlacement::Ready &&
        Direct.Pending.Num() == 3 && Direct.Pending[1].Id == 11 && Direct.Pending[2].Id == 12 &&
        Direct.Pending[2].WallId == 11 && Mass(Direct.Pending[1],7) && Mass(Direct.Pending[2],25) &&
        Mass(Preview,1) && DetachedGroups(Direct.Pending,10) == FGroups{{12}})) return false;
    const auto Removed = Preview.Cells;
    if (!TestTrue(TEXT("右柱承接完整上部，两个独立静态片段均不掉落"),
        PlanWall(Arch.Pending,11,Gap,Gap,EStroke::Erase,Preview,&Braced) == EPlacement::Ready &&
        Braced.Pending.Num() == 3 && Braced.Pending[1].Id == 11 && Braced.Pending[2].Id == 12 &&
        Braced.Pending[2].WallId == 11 && Preview.Cells == Removed && Mass(Braced.Pending[1],7) &&
        Mass(Braced.Pending[2],41) && Floor.Supports(Braced.Pending[2]) &&
        DetachedGroups(Braced.Pending,10).IsEmpty())) return false;

    bool bExact = true;
    for (int32 I = 0; I < Wall::Count; ++I)
    {
        const int32 Col = I % Wall::Columns, Row = I / Wall::Columns;
        const bool bFoot = Col == 8 && Row < 7;
        const bool bUpper = (Col == 8 && Row > 7 && Row <= 16) || (Row == 16 && Col > 8 && Col <= 24);
        const bool bRight = Col == 24 && Row < 16;
        bExact &= Removed[I] == (Col == 8 && Row == 7) &&
            Direct.Pending[1].Cells[I] == uint8(bFoot) && Direct.Pending[2].Cells[I] == uint8(bUpper) &&
            Braced.Pending[1].Cells[I] == uint8(bFoot) && Braced.Pending[2].Cells[I] == uint8((bUpper || bRight));
    }
    TestTrue(TEXT("逐格确认主动擦除、墙脚、上部与新增支撑互不重叠"), bExact);
    Direct.Pending[2].GroupId = 12;
    TestTrue(TEXT("上部移交后不再重复释放"), DetachedGroups(Direct.Pending,10).IsEmpty());

    // 地基以外的底格编号更小，切开后也必须由实际落地的一侧继承旧 ID。
    FWallEdit Ledge, Trimmed;
    const FVector Edge = At(6,0);
    TestTrue(TEXT("伸出地基的底行不能独自受力"),
        PlanWall(Site,10,At(4,0),At(9,0),EStroke::Line,Preview,&Ledge,0) == EPlacement::Ready &&
        PlanWall(Ledge.Pending,11,Edge,Edge,EStroke::Erase,Preview,&Trimmed) == EPlacement::Ready &&
        Trimmed.Pending.Num() == 3 && Trimmed.Pending[1].Id == 11 && Trimmed.Pending[1].Cells[7] &&
        Trimmed.Pending[2].Cells[4] && !Floor.Supports(Trimmed.Pending[2]) &&
        DetachedGroups(Trimmed.Pending,10) == FGroups{{12}});
    return true;
}
#endif
