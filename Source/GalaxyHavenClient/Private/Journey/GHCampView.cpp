#include "Journey/GHCampView.h"
#include "Facility/GHFieldStation.h"
#include "GHVisualMesh.h"

#include "Debug/GHDebug.h"
#include "Engine/World.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/RotatingMovementComponent.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#endif

namespace
{
    UDynamicMeshComponent* AddStationPart(AGHFieldStation& Station, FName Tag)
    {
        auto* Model = GH::Visual::NewMesh(Station, GH::Visual::VertexMaterial());
        Model->ComponentTags.Add(Tag);
        Model->SetupAttachment(Station.GetRootComponent());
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

    UE::Geometry::FDynamicMesh3 BuildStationPart(FStationModel Station, bool bWheel, TConstArrayView<FGHAttendant> Staff = {})
    {
        using namespace UE::Geometry;
        FDynamicMesh3 Mesh;
        GH::Visual::FColoredMesh Model(Mesh);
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
                const auto Point = [&](FVector Corner) { return Center + Rotation.RotateVector(Corner * Extent); };
                Model.Quad(Point(N-U-V),Point(N-U+V),Point(N+U+V),Point(N+U-V),Lit);
            }
        };

        const FColor Steel(48,65,74), Wood(196,126,68), Edge(247,181,74), Jade(35,134,123), Ice(162,235,237);
        // 静态接待员与站点合批，制服、头盔和胸牌共用站点顶点色，无额外 Actor、碰撞或 Tick。
        for (const auto& Person : Staff)
        {
            const auto Suit = Person.Uniform;
            const auto At = [&](double X, double Y, double Z){ return Person.At(Z) + FVector(X,Y,0); };
            for (double Side : {-1.,1.})
            {
                Beam(At(13*Side,0,38),{10,10,36},Steel);
                Beam(At(13*Side,-5,4),{12,16,9},Suit);
                Beam(At(30*Side,0,108),{8,10,17},Suit);
                Beam(At(30*Side,-3,82),{7,8,15},Steel);
                Beam(At(21*Side,0,144),{4,7,8},Suit);
            }
            Beam(At(0,0,97),{21,13,30},Suit);
            Beam(At(0,0,76),{22,14,5},Steel);
            Beam(At(-11,-14,112),{5,2,4},Ice);
            Beam(At(0,0,144),{19,17,17},Steel);
            Beam(At(0,-16,144),{16,3,7},Ice);
            Beam(At(0,0,161),{22,19,5},Suit);
            Beam(At(0,-20,157),{22,6,2},Suit);
        }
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

FText GH::Camp::Title(EGHHubService Service)
{
    switch (Service)
    {
    case EGHHubService::Guide: return INVTEXT("接引官");
    case EGHHubService::Quests: return INVTEXT("委托官");
    case EGHHubService::Skills: return INVTEXT("技能导师");
    case EGHHubService::Shop: return INVTEXT("商人");
    case EGHHubService::Flights: return INVTEXT("星港管理员");
    case EGHHubService::Homes: return INVTEXT("星球管理员");
    default: return FText::GetEmpty();
    }
}

const FGHAttendant* GH::Camp::Nearest(const APawn& Player, const AGHFieldStation& Station)
{
    if (!Station.InRange(Player)) return nullptr;
    const auto Local = Station.GetActorTransform().InverseTransformPosition(Player.GetActorLocation());
    const FGHAttendant* Selected = nullptr;
    double Best = FMath::Square(145.);
    for (const auto& Person : UGHHubStaff::At(Station))
    {
        const double D = FVector::DistSquared(Local, Person.At(95.));
        if (D < Best || (D == Best && (!Selected || Person.Id < Selected->Id)))
        {
            Best = D;
            Selected = &Person;
        }
    }
    return Selected;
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
        Model->SetMesh(BuildStationPart(Parts, false, UGHHubStaff::At(Station)));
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
    const auto* Staff = GetDefault<UGHHubStaff>();
    TSet<EGHHubService> Services;
    for (auto Site : {EGHStationSite::Service, EGHStationSite::Port, EGHStationSite::Training, EGHStationSite::Private})
    {
        const FStationModel Parts{Site == EGHStationSite::Private, true, true, Site};
        TConstArrayView<FGHAttendant> Rows;
        if (Site == EGHStationSite::Service) Rows = Staff->Plaza;
        if (Site == EGHStationSite::Port) Rows = Staff->Port;
        auto Region = AGHFieldStation::LocalRegionBounds();
        for (const auto& Person : Rows)
        {
            Services.Add(Person.Service);
            TestFalse(TEXT("每个服务角色都有可见名称"), GH::Camp::Title(Person.Service).IsEmpty());
            Region += Person.Bounds();
        }
        const auto Base = BuildStationPart(Parts, false, Rows);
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
    TestEqual(TEXT("主星开放六类服务"), Services.Num(), 6);
    return !HasAnyErrors();
}
#endif
