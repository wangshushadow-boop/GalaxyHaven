#include "Building/GHWinch.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Building/GHPartShape.h"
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
        return A.Id == B.Id && A.GroupId == B.GroupId && A.Local == B.Local;
    };
    FPiece Base;
    Base.Kind = EPart::Module;
    Base.Spec.Shape = EGHShape::Cube;
    Base.Spec.Material = 1;
    Base.Id = Base.FloorId = 10;
    Base.Floor = FTransform(FQuat(FVector::RightVector,1.9), FVector(1500,0,95500));
    const FVector Y = FVector::RightVector, Z = FVector::UpVector;
    FGHWinchPoint Right, Edge, Dynamic;
    if (!TestTrue(TEXT("方块挂点不吸附到格心"),MakeWinchPoint(Base,FVector(4,10,6),Y,Right) &&
        Right.Local == FVector(4,10,6) && Right.Id == Base.Id && !Right.GroupId)) return false;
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
    FVector Invalid = FVector::ZeroVector;
    Invalid.Y = std::numeric_limits<double>::infinity();
    RejectHit(TEXT("非有限位置"),Base,Invalid,Z);
    RejectHit(TEXT("非有限法线"),Base,Right.Local,Invalid);
    RejectHit(TEXT("零法线"),Base,Right.Local,FVector::ZeroVector);
    auto Removed = Base;
    Removed.bRemoved = true;
    RejectHit(TEXT("已拆除件"),Removed,Right.Local,Y);
    RejectMove(TEXT("主动拆除时释放"),{Removed},Right,{0});
    auto Fallen = Base;
    Fallen.GroupId = Base.Id;
    auto Fixed = Right;
    TestTrue(TEXT("挂点随同编号成员移交，保留局部位置"),
        RemapWinchPoint({Fallen},Fixed,{0}) && Fixed.GroupId == 10 && Fixed.Local == Right.Local);
    RejectMove(TEXT("动态件不能挂回静态同编号"),{Base},Fixed);

    auto Door = Base;
    Door.Kind = EPart::Module;
    Door.Id = 30;
    Door.HostId = Base.Id;
    Door.Spec.Shape = EGHShape::Rod2;
    Door.Spec.Material = 1;
    Door.LocalCm = FIntVector(0,0,130);
    Door.Rotation = 8;
    const FVector Jamb(0,10,80);
    const auto Pose = Door.Pose();
    FGHWinchPoint Anchor;
    if (!TestTrue(TEXT("旋转方材只锚定实心面，保持局部位置和实例编号"),
        MakeWinchPoint(Door,Pose.InverseTransformPosition(Pose.TransformPosition(Jamb)),
            Pose.InverseTransformVectorNoScale(Pose.TransformVectorNoScale(Y)),Anchor) &&
        Anchor.Id == Door.Id && !Anchor.GroupId && Anchor.Local.Equals(Jamb,.001) &&
        HasWinchMaterial(Door,Anchor))) return false;
    RejectHit(TEXT("方材外部不允许挂绳"),Door,FVector(80,10,0),Y);
    RejectHit(TEXT("方材外表面不能沿反向法线挂绳"),Door,Jamb,-Y);
    auto Phantom = Anchor;
    Phantom.Local = FVector(80,10,0);
    TestFalse(TEXT("复制先到的虚空挂点不显示"),HasWinchMaterial(Door,Phantom));
    RejectMove(TEXT("空处不提供旧挂点的迁移目标"),{Base,Door},Phantom,{1});
    auto Trimmed = Door;
    const FVector At = Pose.TransformPosition(Jamb);
    auto Keep = Anchor;
    if (!TestTrue(TEXT("截去底端后同一挂点的世界坐标不变"),
        Module::Shorten(Trimmed,true,160.) && RemapWinchPoint({Trimmed},Keep,{0}) &&
        At.Equals(Trimmed.Pose().TransformPosition(Keep.LocalPoint(Trimmed.Spec)),.001))) return false;
    if (!TestTrue(TEXT("截去上端后挂点随材料消失"),Module::Shorten(Trimmed,false,120.))) return false;
    RejectMove(TEXT("原挂点不能跟随新中心平移"),{Trimmed},Keep,{0});
    auto Notched = Door;
    if (!TestTrue(TEXT("截短后钻去尾端一角"),Module::Shorten(Notched,false,180.) &&
        Notched.CutLocal(FVector(-10,0,90),22.) && Notched.Drill.Connected())) return false;
    RejectHit(TEXT("平端钻空的角不能绑定"),Notched,FVector(-9,0,90),Z);
    TestTrue(TEXT("同一端面剩余的材料允许绑定并按原料坐标记录"),
        MakeWinchPoint(Notched,FVector(7,0,90),Z,Edge) && HasWinchMaterial(Notched,Edge) &&
        Edge.Local.Equals(FVector(7,0,80),.001) && Edge.LocalPoint(Notched.Spec).Equals(FVector(7,0,90),.001));
    auto Moving = Door;
    Moving.GroupId = 25;
    RejectMove(TEXT("旧挂点不能追随未列入移交清单的残件"),{Base,Moving},Anchor,{0});
    if (!TestTrue(TEXT("方材脱落后同一成员的局部挂点随动态组移动"),
        RemapWinchPoint({Base,Moving},Anchor,{1}) && Anchor.Id == Moving.Id &&
        Anchor.GroupId == Moving.GroupId && Anchor.Local.Equals(Jamb,.001) &&
        HasWinchMaterial(Moving,Anchor) && !HasWinchMaterial(Door,Anchor) &&
        MakeWinchPoint(Moving,Anchor.Local,Y,Dynamic) && Same(Dynamic,Anchor))) return false;
    auto Regrouped = Moving;
    ++Regrouped.GroupId;
    RejectMove(TEXT("已移交成员改组后停止跟随"),{Regrouped},Anchor,{0});
    if (!TestTrue(TEXT("真实钻机切掉方材上端的挂点"),Moving.CutLocal(Jamb,24.) &&
        Moving.Drill.Valid() && Moving.Drill.Edited())) return false;
    RejectHit(TEXT("钻空后的方材上端不能建立新挂点"),Moving,Jamb,Y);
    RejectMove(TEXT("已钻空的局部挂点不能保留在动态组"),{Moving,Base},Anchor,{0});
    TestTrue(TEXT("钻孔释放旧挂点且不影响方材下端"),!HasWinchMaterial(Moving,Anchor) &&
        MakeWinchPoint(Moving,FVector(0,10,-80),Y,Edge) && HasWinchMaterial(Moving,Edge));
    auto Rebuilt = Door;
    ++Rebuilt.Id;
    RejectMove(TEXT("同处重建的门框不继承旧编号挂点"),{Base,Rebuilt},Anchor,{1});
    return true;
}
#endif
