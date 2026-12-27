#include "Building/GHSupportIndex.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Building/GHPartShape.h"
#include "Misc/AutomationTest.h"
#include "Tests/GHSupportTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHWallSupportTest, "GalaxyHaven.GameTools.WallSupport",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext |
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHWallSupportTest::RunTest(const FString&)
{
    using namespace GH::Building;
    using FGroups = TArray<TArray<int32>>;
    const auto Make = [](int32 Id, int32 X, int32 Z, uint8 Rotation, double Length)
    {
        FPiece P;
        P.Id = Id;
        P.FloorId = 1;
        P.Kind = EPart::Module;
        P.Spec.Shape = Length > 100. ? EGHShape::Rod2 : EGHShape::Rod1;
        P.Spec.Material = 1;
        P.Spec.EndCm = Length;
        P.Floor = FTransform(FQuat(FVector::RightVector,1.9),FVector(1500,0,95500));
        P.LocalCm = FIntVector(X,0,Z);
        P.Rotation = Rotation;
        return P;
    };
    // 两米横杆的侧面格心对准两柱，短横档对准截短后仍保留的柱侧格心。
    TArray<FPiece> WallFrame{Make(1,10,10,2,200.),Make(2,-40,70,0,100.),Make(3,40,70,0,100.),
        Make(4,10,130,2,200.),Make(5,0,50,2,60.)};
    WallFrame[0].Contacts = 1;
    TArray<int32> Changed;
    if (!TestTrue(TEXT("五根方材构成窗框，截出的横档同时连接两侧"),
        RebuildContacts(WallFrame,{1,2,3,4,5},Changed,true) && WallFrame[4].SupportCount() == 2 &&
        WallFrame[1].Supports(WallFrame[4]) && WallFrame[2].Supports(WallFrame[4]) &&
        DetachedGroups(WallFrame,1).IsEmpty())) return false;
    const auto BeamPose = WallFrame[3].Pose();
    const double Full = WallFrame[1].MassKg();
    if (!TestTrue(TEXT("左侧缩短失去顶接头，右侧仍承重且横档留在原位"),
        Module::Shorten(WallFrame[1],false,60.) && RebuildContacts(WallFrame,{2},Changed,true) &&
        !WallFrame[3].ReferencesSupport(2) && WallFrame[2].Supports(WallFrame[3]) &&
        WallFrame[1].Supports(WallFrame[4]) && DetachedGroups(WallFrame,1).IsEmpty() &&
        FMath::IsNearlyEqual(WallFrame[1].MassKg(),Full*.6))) return false;
    auto Pending = WallFrame;
    if (!TestTrue(TEXT("两侧缩短只释放顶杆，重复截短不改尺寸"),
        Module::Shorten(Pending[2],false,60.) && !Module::Shorten(Pending[2],false,60.) &&
        RebuildContacts(Pending,{3},Changed,true) && DetachedGroups(Pending,1) == FGroups{{4}} &&
        Pending[3].Pose().Equals(BeamPose) && WallFrame[2].MassKg() == Full)) return false;
    Pending.Add(Make(6,-40,100,0,40.));
    if (!TestTrue(TEXT("原间隙补入短料，既有件编号和姿态不变"),
        RebuildContacts(Pending,{6},Changed,true) && Pending[5].SupportCount() == 2 &&
        DetachedGroups(Pending,1).IsEmpty() && Pending[3].Id == 4 && Pending[3].Pose().Equals(BeamPose) &&
        FMath::IsNearlyEqual(Pending[1].MassKg()+Pending[5].MassKg(),Full))) return false;
    Pending[5].BrokenSupports.Add(4);
    TestTrue(TEXT("接缝断裂后重查接触也不能自动修复"),
        RebuildContacts(Pending,{6},Changed,true) && Pending[5].BrokenSupports == TArray<int32>{4} &&
        DetachedGroups(Pending,1) == FGroups{{4}});
    return true;
}
#endif
