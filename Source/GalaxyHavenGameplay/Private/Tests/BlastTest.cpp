#include "Building/GHBuildGeometry.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Building/GHBuildingGrid.h"
#include "Building/GHPartShape.h"
#include "Misc/AutomationTest.h"
#include "Tests/GHSupportTest.h"
#include <limits>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHBlastTest, "GalaxyHaven.GameTools.Blast",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext |
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHBlastTest::RunTest(const FString&)
{
    using namespace GH::Building;
    FPiece Foot;
    Foot.Id = Foot.FloorId = 1;
    Foot.Kind = EPart::Module;
    Foot.Spec.Shape = EGHShape::Rod1;
    Foot.Spec.Material = 1;
    Foot.LocalCm = FIntVector(0,0,50);
    auto Top = Foot;
    Top.Id = 2;
    Top.LocalCm.Z = 150;
    auto Side = Foot;
    Side.Id = 3;
    Side.LocalCm.X = 20;
    Foot.Contacts = 1;
    TArray<FPiece> Model{Foot,Top,Side};
    TArray<int32> Changed;
    if (!TestTrue(TEXT("同一支点分别承载顶杆与侧杆"),RebuildContacts(Model,{1,2,3},Changed,true) &&
        DetachedGroups(Model,1).IsEmpty())) return false;
    FStructureEdit Edit;
    const FVector Center(0,0,50);
    FBuildingGrid Grid;
    Grid.Reset(Model);
    if (!TestTrue(TEXT("中段炸断为两片，切点相切的侧杆保留，原图不变"),
        PlanBlast(Model,Center,10.,Edit,&Grid) == EPlacement::Ready &&
        Edit.Changed == TArray<int32>{0,3} && Edit.Pending.Num() == 2 &&
        Edit.Pending[0].Id == 1 && Edit.Pending[1].Id == 4 && Edit.FragmentSources.FindRef(4) == 1 &&
        Edit.Pending[0].Connected() && Edit.Pending[1].Connected() &&
        Edit.Pending[0].VolumeCm3()+Edit.Pending[1].VolumeCm3() < Foot.VolumeCm3() &&
        !Model[0].Drill.Edited() && Model[2].Fixed())) return false;
    const auto Reject = [&](const TArray<FPiece>& Parts, FVector Point, double Radius, EPlacement Expected)
    {
        return PlanBlast(Parts,Point,Radius,Edit) == Expected && Edit.Changed == TArray<int32>{0,3} &&
            Edit.Pending.Num() == 2 && Edit.FragmentSources.FindRef(4) == 1;
    };
    auto Duplicate = Model;
    Duplicate.Last().Id = 1;
    const double Inf = std::numeric_limits<double>::infinity();
    TestTrue(TEXT("空爆、重复编号、无效半径和球心都不覆盖上一份结果"),
        Reject(Model,FVector(1000,0,0),10.,EPlacement::Miss) &&
        Reject(Duplicate,Center,100.,EPlacement::Invalid) &&
        Reject(Model,Center,0.,EPlacement::Invalid) && Reject(Model,Center,-1.,EPlacement::Invalid) &&
        Reject(Model,Center,Inf,EPlacement::Invalid) && Reject(Model,FVector(0,0,Inf),1.,EPlacement::Invalid));
    Top.GroupId = 2;
    Side.bRemoved = true;
    const TArray<FPiece> History{Foot,Top,Side};
    TestTrue(TEXT("历史记录和动态组不再进入爆破清单"),
        PlanBlast(History,Center,1000.,Edit) == EPlacement::Ready &&
        Edit.Changed == TArray<int32>{0} && Edit.Pending.Num() == 1 && Edit.Pending[0].bRemoved &&
        History[1].GroupId == 2 && !History[1].bRemoved);
    auto Angled = Foot;
    Angled.Floor = FTransform(FQuat(FVector::RightVector,1.9),FVector(1500,0,95500));
    Angled.Twist = FQuat(FVector::ForwardVector,.23);
    if (!TestTrue(TEXT("倾斜方材截短后钻去尾端一角"),
        Module::Shorten(Angled,false,80.) && Angled.CutLocal(FVector(-10.,0.,40.),22.) &&
        Angled.Connected())) return false;
    const auto Pose = Angled.Pose();
    const FVector Empty = Pose.TransformPosition(FVector(-9.,0.,39.));
    const FVector Plane = Pose.TransformPosition(FVector(6.,0.,40.));
    const FVector Normal = Pose.GetUnitAxis(EAxis::Z);
    TestTrue(TEXT("钻空处不会误爆，球到倾斜端面余料的距离决定命中"),
        !Geometry::BlastHits(Angled,Empty,2.) && PlanBlast({Angled},Empty,2.,Edit) == EPlacement::Miss &&
        !Geometry::BlastHits(Angled,Plane+Normal*2.,1.99) &&
        Geometry::BlastHits(Angled,Plane+Normal*2.,2.01) &&
        PlanBlast({Angled},Plane,1.,Edit) == EPlacement::Ready);
    if (!TestTrue(TEXT("钻去斜杆中段"),Angled.CutLocal(FVector::ZeroVector,22.))) return false;
    TestTrue(TEXT("钻孔内部无命中，擦及余料时只登记一次"),
        !Geometry::BlastHits(Angled,Pose.GetLocation(),9.) &&
        PlanBlast({Angled},Pose.GetLocation(),11.,Edit) == EPlacement::Ready &&
        !Edit.Changed.IsEmpty() && Edit.Changed[0] == 0 && Edit.Changed.FindLast(0) == 0);
    return true;
}
#endif
