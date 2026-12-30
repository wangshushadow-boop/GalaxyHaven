#include "Journey/GHCampView.h"
#include "Facility/GHFieldStation.h"
#include "Components/DynamicMeshComponent.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "Materials/MaterialInterface.h"

#include "Debug/GHDebug.h"
#include "Engine/World.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/RotatingMovementComponent.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#endif

namespace
{
    UDynamicMeshComponent* AddStationPart(AGHFieldStation& Station, FName Tag)
    {
        auto* Model = NewObject<UDynamicMeshComponent>(&Station);
        Model->ComponentTags.Add(Tag);
        Model->SetupAttachment(Station.GetRootComponent());
        Model->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Model->SetCanEverAffectNavigation(false);
        Model->SetTangentsType(EDynamicMeshComponentTangentsMode::NoTangents);
        Model->SetMaterial(0, LoadObject<UMaterialInterface>(nullptr,
            TEXT("/Engine/EngineDebugMaterials/VertexColorViewMode_ColorOnly.VertexColorViewMode_ColorOnly")));
        Model->RegisterComponent();
        return Model;
    }

    struct FStationModel
    {
        bool bMill, bWood, bMetal;
        EGHStationSite Site = EGHStationSite::Private;
        bool HasWheel() const { return Site != EGHStationSite::Port && Site != EGHStationSite::Training; }
        FVector WheelMount() const { return bMill ? FVector(15,-11,90) : FVector(0,22,135); }
    };

    UE::Geometry::FDynamicMesh3 BuildStationPart(FStationModel Station, bool bWheel)
    {
        using namespace UE::Geometry;
        FDynamicMesh3 Mesh;
        Mesh.EnableAttributes();
        Mesh.Attributes()->EnablePrimaryColors();
        auto* Colors = Mesh.Attributes()->PrimaryColors();
        const auto Beam = [&](FVector Center, FVector Extent, FColor Tint, double Pitch = 0.)
        {
            const FQuat Rotation = FRotator(Pitch, 0, 0).Quaternion();
            for (int Axis = 0; Axis < 3; ++Axis)
            for (double Sign : {-1., 1.})
            {
                FVector N = FVector::ZeroVector, U = N, V = N;
                N[Axis] = Sign;
                U[(Axis+1)%3] = Sign;
                V[(Axis+2)%3] = 1;
                const FVector D = Rotation.RotateVector(N);
                const auto Lit = FLinearColor(Tint) * float(.75 + .21*D.Z + .14*D.X - .09*D.Y);
                const int32 Base = Mesh.VertexCount();
                for (auto Corner : {N-U-V, N-U+V, N+U+V, N+U-V})
                {
                    Mesh.AppendVertex(Center + Rotation.RotateVector(Corner * Extent));
                    Colors->AppendElement(FVector4f(Lit.R,Lit.G,Lit.B,1));
                }
                for (auto Face : {FIndex3i(Base,Base+1,Base+2), FIndex3i(Base,Base+2,Base+3)})
                    Colors->SetTriangle(Mesh.AppendTriangle(Face), Face);
            }
        };

        const FColor Steel(48,65,74), Wood(196,126,68), Edge(247,181,74), Jade(35,134,123), Ice(162,235,237);
        if (Station.Site == EGHStationSite::Port)
        {
            for (double X : {-65.,65.})
            {
                Beam({X,0,70},{9,10,87},Steel);
                Beam({X,-11,79},{4,2,66},Ice);
                Beam({X,0,5},{11,30,10},Jade);
            }
            Beam({0,0,158},{76,13,9},Jade);
            for (double Sign : {-1.,1.}) Beam({Sign*12,-14,158},{14,2,3},Ice,-24*Sign);
            return Mesh;
        }
        if (Station.Site == EGHStationSite::Training)
        {
            Beam({0,0,52},{8,8,69},Wood);
            Beam({0,0,120},{35,7,35},Steel,45.);
            Beam({0,-8,120},{25,2,25},Edge,45.);
            Beam({0,-11,120},{14,2,14},Steel,45.);
            Beam({0,-14,120},{6,2,6},Edge,45.);
            return Mesh;
        }
        if (bWheel)
        {
            if (Station.bMill)
            {
                for (int Angle = 0; Angle < 180; Angle += 15)
                    Beam({0,0,0},{24,2,3},Ice, Angle);
                Beam({0,-3,0},{6,3,6},Edge);
                Beam({14,-3,0},{6,1,2},Steel);
            }
            else
            {
                Beam({0,0,0},{8,2,8},Ice,45);
                Beam({0,-3,5},{2,1,4},Edge);
            }
            return Mesh;
        }
        for (int X : {-51, 51})
        for (int Y : {-26, 26}) Beam({double(X),double(Y),23},{6,6,42},Steel);
        Beam({0,0,61},{66,38,6},Wood);
        Beam({0,0,52},{63,36,4},Steel);
        if (Station.bMill)
        {
            Beam({0,0,71},{64,33,4},Jade);
            Beam({0,0,84},{52,10,9},Wood);
        }
        else
        {
            for (double X : {-55.,55.}) Beam({X,27,115},{4,4,51},Steel);
            Beam({0,0,168},{76,46,5},Jade);
            Beam({0,-46,166},{76,3,6},Edge);
            Beam({0,26,135},{20,3,14},Steel);
            if (Station.bWood)
                for (double Y : {-18.,0.,18.}) Beam({-31,Y,75},{27,7,7},Wood);
            if (Station.bMetal)
                for (double Y : {-12.,12.}) Beam({33,Y,76},{16,9,8},Ice,10);
        }
        return Mesh;
    }
}

void GH::Camp::DrawStation(AGHFieldStation& Station, bool bOperationOnly)
{
    if (!Station.IsAreaActive())
    {
        if (auto* Motor = Station.FindComponentByClass<URotatingMovementComponent>()) Motor->DestroyComponent();
        if (auto* Wheel = Station.FindComponentByTag<UDynamicMeshComponent>(TEXT("StationWheel"))) Wheel->DestroyComponent();
        if (auto* Base = Station.FindComponentByTag<UDynamicMeshComponent>(TEXT("StationBase"))) Base->DestroyComponent();
        return;
    }
    // 采集点只在首次显示或余量变化时重建。运转切换只改变锯片或营地指示轮的本地转速。
    const FStationModel Parts{Station.FloorId != 0, Station.Remaining(EGHAction::Harvest) != 0,
        Station.Remaining(EGHAction::Mine) != 0, Station.Site()};
    auto* Model = Station.FindComponentByTag<UDynamicMeshComponent>(TEXT("StationBase"));
    if (!Model || !bOperationOnly)
    {
        if (!Model) Model = AddStationPart(Station, TEXT("StationBase"));
        Model->SetMesh(BuildStationPart(Parts, false));
    }
    if (!Parts.HasWheel()) return;
    auto* Wheel = Station.FindComponentByTag<UDynamicMeshComponent>(TEXT("StationWheel"));
    if (!Wheel) Wheel = AddStationPart(Station, TEXT("StationWheel"));
    // 安装面可晚于区域激活到达。复用已有组件，按最终的设施类型校正轮子。
    const FVector Mount = Parts.WheelMount();
    if (!Wheel->GetRelativeLocation().Equals(Mount))
    {
        Wheel->SetRelativeLocation(Mount);
        Wheel->SetMesh(BuildStationPart(Parts, true));
    }
    auto* Motor = Station.FindComponentByClass<URotatingMovementComponent>();
    if (!Motor)
    {
        Motor = NewObject<URotatingMovementComponent>(&Station);
        Motor->SetUpdatedComponent(Wheel);
        Motor->RegisterComponent();
    }
    else if (!bOperationOnly) return;

    // 运转时长不等于工单时长。每轮启动只读取一次本机周期，晚加入直接定位当前相位。
    Motor->SetComponentTickEnabled(Station.IsOperating());
    if (!Station.IsOperating()) return;
    const auto* Game = Station.GetWorld()->GetGameState();
    const double Age = Game ? FMath::Max(0., Game->GetServerWorldTimeSeconds() - Station.OperationStart()) : 0.;
    const double Period = GH::Debug::Read(Station.GetWorld(), EGHParam::AnimStationLoopMs) / 1000.;
    Motor->RotationRate = FRotator(360. / Period, 0., 0.);
    Wheel->SetRelativeRotation(Motor->RotationRate * FMath::Fmod(Age, Period));
}

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHStationBoundsTest, "GalaxyHaven.Planet.StationBounds",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FGHStationBoundsTest::RunTest(const FString&)
{
    const FBox Region = AGHFieldStation::LocalRegionBounds();
    for (auto Site : {EGHStationSite::Service, EGHStationSite::Port, EGHStationSite::Training, EGHStationSite::Private})
    {
        const FStationModel Parts{Site == EGHStationSite::Private, true, true, Site};
        const auto Base = BuildStationPart(Parts, false);
        FBox Bounds(ForceInit);
        for (int32 Id : Base.VertexIndicesItr()) Bounds += Base.GetVertex(Id);
        if (Parts.HasWheel())
        {
            const auto Wheel = BuildStationPart(Parts, true);
            // 以安装点为球心，覆盖任意转角。
            for (int32 Id : Wheel.VertexIndicesItr())
                Bounds += FBox::BuildAABB(Parts.WheelMount(), FVector(Wheel.GetVertex(Id).Size()));
        }
        TestTrue(TEXT("公共站点及私人设施均在区块订阅范围内"),
            Region.IsInsideOrOn(Bounds.Min) && Region.IsInsideOrOn(Bounds.Max));
    }
    return !HasAnyErrors();
}
#endif
