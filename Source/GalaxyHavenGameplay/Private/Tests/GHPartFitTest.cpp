#include "Building/GHModulePlacement.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Building/GHStockSolid.h"
#include "Inventory/GHStock.h"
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
    auto Fit = [&](int32 Turns, FGHGrip Grip = {})
    {
        Child = Host;
        Child.Id = 2;
        return Module::Fit(Host,Host.Pose().TransformPosition(FVector(0.,0.,100.)),
            Host.Pose().GetUnitAxis(EAxis::Z),Turns,Child,Grip);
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
    FGHGrip Grip;
    Grip.bManual = true;
    Grip.Local.Z = -1.;
    TestTrue(TEXT("手调到首端搭接半格"),Fit(8,Grip) == EPlacement::Ready && Child.LocalCm.X == 100);
    Grip.Local.Z = 1.;
    TestTrue(TEXT("换到尾端时仍落在同一支座"),Fit(8,Grip) == EPlacement::Ready && Child.LocalCm.X == -100);
    for (uint8 Material = 1; Material <= GH::Stock::MaterialCount; ++Material)
    {
        Host.Spec.Material = Material;
        TestTrue(TEXT("偶数格单件在柱顶精确居中"),Fit(8) == EPlacement::Ready &&
            FMath::IsNearlyZero(Child.LocalCm.X+Child.SubCm.X,1.e-6));
        auto Neighbor = Child;
        Neighbor.Id = 3;
        Neighbor.LocalCm += FIntVector(-3,24,0);
        TestTrue(TEXT("单件与邻件消缝并对齐端头"),
            Module::Fit(Host,Host.Pose().TransformPosition(FVector(0,0,100)),Host.Pose().GetUnitAxis(EAxis::Z),
                8,Child,{},FQuat::Identity,nullptr,{Host,Neighbor}) == EPlacement::Ready &&
            Child.LocalCm.X == -3 && Child.LocalCm.Y == 4 && Module::ContactFace(Neighbor,Child));
        Grip.Local.Z = -.735;
        TestTrue(TEXT("不同材质靠近格心时统一轻吸附"),
            Fit(8,Grip) == EPlacement::Ready && Host.Supports(Child) &&
            FMath::IsNearlyEqual(Child.LocalCm.X+Child.SubCm.X,70.,1.e-6));
        Grip.Local.Z = -.76;
        TestTrue(TEXT("超过吸附范围保留真实位置，按实际接面支撑"),
            Fit(8,Grip) == EPlacement::Ready && Host.Supports(Child) &&
            FMath::IsNearlyEqual(Child.LocalCm.X+Child.SubCm.X,76.,1.e-6));
    }
    Host.Spec.Material = 1;
    Grip.Local.Z = -.7;
    TestTrue(TEXT("精调到第二格仍合法"),Fit(8,Grip) == EPlacement::Ready && Child.LocalCm.X == 70);
    Grip.Local.Z = 1.01;
    TestTrue(TEXT("越界拒绝"),Fit(8,Grip) == EPlacement::Invalid);
    Grip.bManual = false;
    Grip.Local.Z = .5;
    TestFalse(TEXT("自动模式不接受额外偏移"),Grip.Valid());
    Grip.bManual = true;
    Grip.Local = FVector::ZeroVector;

    Host.Twist = FQuat(FVector::UpVector,UE_DOUBLE_PI/6.);
    const auto Axis = Host.Pose().GetUnitAxis(EAxis::X);
    const auto Seat = Host.Pose().TransformPosition(FVector(10.,0.,0.));
    Child = Host;
    Child.Id = 2;
    TestTrue(TEXT("自动抓取不继承宿主角度"),
        Module::Fit(Host,Seat,Axis,0,Child) == EPlacement::Ready && Module::Orientation(Child).IsIdentity());
    TestTrue(TEXT("主动选定与宿主相同的角度可沿格点拼接"),
        Module::Fit(Host,Seat,Axis,0,Child,{},Host.Twist) == EPlacement::Ready && Host.Supports(Child) &&
        Module::Orientation(Child).Equals(Host.Twist) && !Module::Solid::Intersects(Host,Child));
    TestTrue(TEXT("手调抓点保持玩家姿态，局部交叠仍有支撑"),
        Module::Fit(Host,Seat,Axis,0,Child,Grip) == EPlacement::Ready &&
        Child.Twist.IsIdentity() && Module::Solid::Intersects(Host,Child) && Host.Supports(Child));

    Host.Twist = FQuat::Identity;
    Child = Host;
    Child.Id = 2;
    const auto Top = Host.Pose().TransformPosition(FVector(0.,0.,100.));
    const auto Twist = FQuat(FVector::RightVector,UE_DOUBLE_PI/3.);
    TestTrue(TEXT("斜放时平端中心贴水平支座，局部交叠提供支撑"),
        Module::Fit(Host,Top,Host.Pose().GetUnitAxis(EAxis::Z),0,Child,Grip,Twist) == EPlacement::Ready &&
        Child.Spec.StartCm == 0. &&
        Child.Pose().TransformPosition(FVector(0.,0.,-100.)).Equals(Top,1.e-6) &&
        FMath::IsNearlyEqual(Module::SpanCm(Child.Spec),200.,.0001) &&
        Module::Solid::Intersects(Host,Child) && Host.Supports(Child));
    return true;
}
#endif
