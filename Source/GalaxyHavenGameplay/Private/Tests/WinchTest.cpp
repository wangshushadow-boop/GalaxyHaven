#include "Building/GHWinch.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include <limits>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHWinchTest, "GalaxyHaven.GameTools.Winch",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext |
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHWinchTest::RunTest(const FString&)
{
    using namespace GH::Building;
    TestTrue(TEXT("松弛、刚好绷直、快速靠拢时均不施加推力"),
        WinchTension(-1, 500, .01, 1e6) == 0 && WinchTension(0, 500, .01, 1e6) == 0 &&
        WinchTension(10, -40, .01, 1e6) == 0);
    TestTrue(TEXT("双动端按约化质量施力，固定端限力，轻片限加速度"),
        WinchTension(10, 0, .01, 1e6) == 49000 && WinchTension(10, 0, .02, 1e6) == 24500 &&
        WinchTension(300, 0, 0, 1.6e6) == 1.6e6 && WinchTension(100, 0, .5, 1e6) == 5600);
    TestTrue(TEXT("无效配置和速度不施力"),
        WinchTension(10, 0, .01, -1) == 0 && WinchTension(10, std::numeric_limits<double>::infinity(), .01, 1e6) == 0);
    const auto Same = [](const FGHWinchPoint& A, const FGHWinchPoint& B)
    {
        return A.Id == B.Id && A.GroupId == B.GroupId && A.WallId == B.WallId &&
            A.Cell == B.Cell && A.Local == B.Local;
    };
    FPiece Base;
    Base.Id = Base.FloorId = 10;
    Base.Floor = FTransform(FQuat(FVector::RightVector,1.9), FVector(1500,0,95500));
    auto Panel = Base;
    Panel.Kind = EPart::Wall;
    Panel.Id = 20;
    Panel.Slot = 1;
    const TArray<FPiece> House{Base,Panel};
    const FVector X = FVector::ForwardVector, Y = FVector::RightVector, Z = FVector::UpVector;
    const FVector RightHit(10,94,103), TopHit(10,0,103), Middle(10,0,0);
    FGHWinchPoint Right, Top, Hole;
    if (!TestTrue(TEXT("整墙记录原编号和实际命中位置，不吸附到格心"),
        MakeWinchPoint(Panel,RightHit,X,Right) && Right.Id == 20 && Right.WallId == 20 &&
        Right.GroupId == 0 && Right.Cell == 11 * Wall::Columns + 22 && Right.Local == RightHit &&
        MakeWinchPoint(Panel,TopHit,X,Top) && MakeWinchPoint(Panel,Middle,X,Hole))) return false;
    FGHWinchPoint Edge;
    auto CutFirst = Panel;
    CutFirst.WallId = Panel.Id;
    CutFirst.Cells.Init(1, Wall::Count);
    CutFirst.Cells[Right.Cell] = 0;
    TestTrue(TEXT("建筑变化先到时隐藏旧挂点，保留同编号的其他实心格"),
        !HasWinchMaterial(CutFirst, Right) && HasWinchMaterial(CutFirst, Top) && HasWinchMaterial(Panel, Right));
    TestTrue(TEXT("沿法线内退判定侧边、顶面与正面角点归属"),
        MakeWinchPoint(Panel,FVector(0,-200,0),-Y,Edge) && Edge.Cell == 6 * Wall::Columns + 8 &&
        MakeWinchPoint(Panel,FVector(0,0,130),Z,Edge) && Edge.Cell == 12 * Wall::Columns + 18 &&
        MakeWinchPoint(Panel,FVector(10,200,130),X,Edge) && Edge.Cell == 13 * Wall::Columns + 27);
    const auto RejectHit = [&](const TCHAR* Label, const FPiece& Part, FVector Local, FVector Normal)
    {
        auto Saved = Right;
        TestTrue(Label, !MakeWinchPoint(Part,Local,Normal,Saved) && Same(Saved,Right));
    };
    const auto RejectMove = [&](const TCHAR* Label, const TArray<FPiece>& Pieces, FGHWinchPoint Point,
        TConstArrayView<int32> Changed = {})
    {
        const auto Before = Point;
        TestTrue(Label, !RemapWinchPoint(Pieces,Point,Changed) && Same(Before,Point));
    };
    FGHWinchPoint Cap;
    TestTrue(TEXT("无梁墙顶可挂单端"), MakeWinchPoint(Panel,FVector(10,10,160),X,Cap));
    auto WithBeam = House;
    auto Beam = Panel;
    Beam.Kind = EPart::Beam;
    Beam.Id = 21;
    WithBeam.Add(Beam);
    Wall::RefreshCovers(WithBeam);
    RejectMove(TEXT("新梁接管封边后不继承旧墙挂点"), WithBeam,Cap,{2});

    RejectHit(TEXT("超出墙厚不能绑定"), Panel,FVector(11,0,0),X);
    RejectHit(TEXT("空的延伸格不能绑定"), Panel,FVector(10,210,0),X);
    RejectHit(TEXT("拒绝反向侧面法线"), Panel,FVector(0,200,0),-Y);
    RejectHit(TEXT("零法线无效"), Panel,TopHit,FVector::ZeroVector);
    FVector Invalid = TopHit;
    Invalid.Y = std::numeric_limits<double>::infinity();
    RejectHit(TEXT("非有限位置无效"), Panel,Invalid,X);
    RejectHit(TEXT("非有限法线无效"), Panel,TopHit,Invalid);
    auto Bad = Panel;
    Bad.Cells = {1};
    RejectHit(TEXT("格表残缺不能绑定"), Bad,Middle,X);
    Bad = Panel;
    Bad.bRemoved = true;
    RejectHit(TEXT("已删除构件不能绑定"), Bad,Middle,X);
    auto InvalidCell = Right;
    InvalidCell.Cell = Wall::Count;
    RejectMove(TEXT("无效挂点格号不可查表"), House,InvalidCell);

    const FVector Bottom(0,0,-130), Ceiling(0,0,130);
    FPiece Preview;
    FWallEdit Split, Merged, Dropped;
    if (!TestTrue(TEXT("竖切生成两片独立静态墙"),
        PlanWall(House,20,Bottom,Ceiling,Wall::EStroke::Cut,Preview,&Split) == EPlacement::Ready &&
        Split.Pending.Num() == 3 && DetachedGroups(Split.Pending,10).IsEmpty())) return false;
    RejectMove(TEXT("挂点格被切掉必须释放"), Split.Pending,Hole,Split.Changed);
    RejectHit(TEXT("已挖空区域不能新建挂点"), Split.Pending[1],Middle,X);
    TestTrue(TEXT("洞内侧面归属右片第一列"), MakeWinchPoint(Split.Pending[2],
        FVector(0,3. * Wall::CellWidth,0),-Y,Edge) && Edge.Cell == 6 * Wall::Columns + 21);
    TestTrue(TEXT("挂点随右侧新片迁移，原墙编号和局部坐标不变"),
        RemapWinchPoint(Split.Pending,Right,Split.Changed) && Right.Id == 21 &&
        Right.GroupId == 0 && Right.WallId == 20 && Right.Local == RightHit);
    if (!TestTrue(TEXT("补回后右片并入原件，挂点回到合片"),
        PlanWall(Split.Pending,20,Bottom,Ceiling,Wall::EStroke::Patch,Preview,&Merged) == EPlacement::Ready &&
        Merged.Pending[2].bRemoved && RemapWinchPoint(Merged.Pending,Right,Merged.Changed) &&
        Right.Id == 20 && Right.Local == RightHit && MakeWinchPoint(Merged.Pending[1],TopHit,X,Top))) return false;

    // 横切后上片编号为 22。只在本次移交时允许原来的固定挂点迁到这个组。
    if (!TestTrue(TEXT("横切后仅顶片失去支撑"),
        PlanWall(Merged.Pending,20,FVector(0,-200,0),FVector(0,200,0),Wall::EStroke::Cut,Preview,&Dropped)
            == EPlacement::Ready && Dropped.Pending.Num() == 4 &&
        DetachedGroups(Dropped.Pending,10) == TArray<TArray<int32>>{{22}})) return false;
    Dropped.Pending[3].GroupId = 22;
    RejectMove(TEXT("不追随本次移交清单外的旧残件"), Dropped.Pending,Top,{1});
    FGHWinchPoint Dynamic;
    if (!TestTrue(TEXT("切割移交与直接挂上动态片得到相同局部点"),
        RemapWinchPoint(Dropped.Pending,Top,Dropped.Changed) && Top.Id == 22 && Top.GroupId == 22 &&
        MakeWinchPoint(Dropped.Pending[3],TopHit,X,Dynamic) && Same(Top,Dynamic))) return false;
    FWallEdit Restored, Recuts;
    FGHWinchPoint Fresh;
    if (!TestTrue(TEXT("补回同一格后，旧动态点仍跟随原残件，新点属于静态片"),
        PlanWall(Dropped.Pending,20,Bottom,Ceiling,Wall::EStroke::Patch,Preview,&Restored) == EPlacement::Ready &&
        RemapWinchPoint(Restored.Pending,Dynamic,Restored.Changed) && Same(Dynamic,Top) &&
        MakeWinchPoint(Restored.Pending[1],TopHit,X,Fresh) && Fresh.Id == 20 && !Fresh.GroupId &&
        Fresh.Cell == Top.Cell)) return false;
    if (!TestTrue(TEXT("再次挖掉新补的格子"),
        PlanWall(Restored.Pending,20,TopHit,TopHit,Wall::EStroke::Cut,Preview,&Recuts) == EPlacement::Ready))
        return false;
    RejectMove(TEXT("新挂点不得吸回同格旧动态片"), Recuts.Pending,Fresh,Recuts.Changed);
    auto Drilled = Restored.Pending;
    Drilled[3].Drill.Remaining = .5f;
    Drilled[3].Drill.Boxes.Add(FBox::BuildAABB(FVector(0,100,100),FVector(10,50,20)));
    RejectHit(TEXT("原格仍属于残墙，钻空位置不能重新挂绳"), Drilled[3],TopHit,X);
    RejectMove(TEXT("残墙上的挂点被钻空时立即释放"), Drilled,Dynamic,{3});
    TestFalse(TEXT("客户端同步隐藏已钻空的挂点"), HasWinchMaterial(Drilled[3],Dynamic));
    auto Cleared = Restored.Pending;
    Cleared[3].GroupId = 21;
    RejectMove(TEXT("原成员换组仍应释放"), Cleared,Dynamic,{3});
    Cleared[3].GroupId = 0;
    Cleared[3].bRemoved = true;
    RejectMove(TEXT("残件清理不允许吸回补墙后的同格静态片"), Cleared,Dynamic,{3});
    auto Replacement = Panel;
    Replacement.Id = 23;
    RejectMove(TEXT("原址重建不得继承旧墙挂点"), {Base,Replacement},Fresh,{1});

    FGHWinchPoint Fixed;
    auto Fallen = Base;
    Fallen.GroupId = 10;
    TestTrue(TEXT("非墙件按构件编号移交，重排后仍保持命中位置"),
        MakeWinchPoint(Base,FVector(0,0,20),Z,Fixed) && Fixed.Cell == INDEX_NONE && !Fixed.WallId &&
        RemapWinchPoint({Panel,Fallen},Fixed,{1}) && Fixed.GroupId == 10 && Fixed.Local == FVector(0,0,20));
    RejectMove(TEXT("非墙动态件也不能重新挂回静态同编号"), House,Fixed);
    return true;
}
#endif
