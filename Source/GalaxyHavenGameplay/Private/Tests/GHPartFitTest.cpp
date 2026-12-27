#include "Building/GHModulePlacement.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Building/GHStockSolid.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHStockFitTest,"GalaxyHaven.Building.StockFit",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext |
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHStockFitTest::RunTest(const FString&)
{
    using namespace GH::Building;
    FPiece Host;
    Host.Kind = EPart::Module;
    Host.Id = Host.FloorId = 1;
    Host.Spec.Shape = EGHShape::Rod2;
    Host.Spec.Material = 1;
    Host.Floor = FTransform(FRotator(-18.,44.,12.),FVector(173.,42.,1024.));
    auto Child = Host;
    Child.Id = 2;
    auto Fit = [&](int32 Turns, FIntPoint Offset = FIntPoint::ZeroValue)
    {
        Child = Host;
        Child.Id = 2;
        return Module::Fit(Host,Host.Pose().TransformPosition(FVector(0.,0.,100.)),
            Host.Pose().GetUnitAxis(EAxis::Z),Turns,Child,Offset);
    };
    TestTrue(TEXT("姿态越界拒绝"),Fit(-1) == EPlacement::Invalid && Fit(24) == EPlacement::Invalid);
    TArray<FQuat> Used;
    for (int32 Turns = 0; Turns < 24; ++Turns)
    {
        if (!TestTrue(TEXT("两件在倾斜地表上六面四向拼接，接面不穿插"),Fit(Turns) == EPlacement::Ready &&
            Host.Supports(Child) && !Module::Solid::Intersects(Host,Child))) return false;
        const auto Facing = Module::Orientation(Child);
        TestFalse(TEXT("正交姿态不能重复"),Used.ContainsByPredicate([&](FQuat Q){ return Q.Equals(Facing); }));
        Used.Add(Facing);
    }
    TestTrue(TEXT("从梁的首格向内错移一格仍贴合"),
        Fit(8,FIntPoint(-20,0)) == EPlacement::Ready && Child.LocalCm.X == 70);
    TestTrue(TEXT("从梁的首格向外错移一格失去支撑"),Fit(8,FIntPoint(20,0)) == EPlacement::NeedSupport);
    TestTrue(TEXT("杆身悬空，不能只靠一条棱连接"),Fit(8,FIntPoint(0,20)) == EPlacement::NeedSupport);
    FGHBuildRequest Request;
    constexpr int32 LimitCm = 1024 * Module::PitchCm;
    Request.FaceOffset = FIntPoint(-LimitCm,LimitCm);
    TestTrue(TEXT("双轴边界"),Request.ValidOffset());
    Request.FaceOffset.X = LimitCm+1;
    TestFalse(TEXT("横轴越界"),Request.ValidOffset());
    Request.FaceOffset = FIntPoint(0,-LimitCm-1);
    TestFalse(TEXT("纵轴越界"),Request.ValidOffset());

    Host.Twist = FQuat(FVector::UpVector,UE_DOUBLE_PI/6.);
    const auto Axis = Host.Pose().GetUnitAxis(EAxis::X);
    const auto Seat = Host.Pose().TransformPosition(FVector(10.,0.,0.));
    Child = Host;
    Child.Id = 2;
    TestTrue(TEXT("连续旋转后智能对齐仍可沿自身格点拼接"),
        Module::Fit(Host,Seat,Axis,0,Child) == EPlacement::Ready && Host.Supports(Child) &&
        Module::Orientation(Child).Equals(Host.Twist) && !Module::Solid::Intersects(Host,Child));
    TestTrue(TEXT("关闭智能对齐后保持玩家姿态，局部交叠仍有支撑"),
        Module::Fit(Host,Seat,Axis,0,Child,{},FQuat::Identity,true) == EPlacement::Ready &&
        Child.Twist.IsIdentity() && Module::Solid::Intersects(Host,Child) && Host.Supports(Child));

    Host.Twist = FQuat::Identity;
    Child = Host;
    Child.Id = 2;
    const auto Top = Host.Pose().TransformPosition(FVector(0.,0.,100.));
    const auto Twist = FQuat(FVector::RightVector,UE_DOUBLE_PI/3.);
    TestTrue(TEXT("斜放时平端中心贴水平支座，局部交叠提供支撑"),
        Module::Fit(Host,Top,Host.Pose().GetUnitAxis(EAxis::Z),0,Child,{},Twist,true) == EPlacement::Ready &&
        Child.Spec.StartCm == 0. &&
        Child.Pose().TransformPosition(FVector(0.,0.,-100.)).Equals(Top,1.e-6) &&
        FMath::IsNearlyEqual(Module::SpanCm(Child.Spec),200.,.0001) &&
        Module::Solid::Intersects(Host,Child) && Host.Supports(Child));
    return true;
}
#endif
